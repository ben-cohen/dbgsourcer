/*
 * dbgsourcer.c: Fetch source code for gdb/lldb using an arbitrary command
 *
 * Compile using:
 *   gcc -Wall -ggdb \
 *       -shared -fPIC \
 *       -o dbgsourcer.so -ldl dbgsourcer.c \
 *       -Wfatal-errors -Werror
 *
 * `dbgsourcer` is a Linux `LD_PRELOAD` library to simulate a mounted
 * filesystem in order to provide source files to `gdb` or `lldb` that are
 * provided by an arbitrary command, so they do not need to be real files in
 * the Linux host's filesystem.
 *
 *
 * License and copyright
 * ---------------------
 *
 * This file is licensed under the MIT License.
 *
 * Copyright (c) 2025 Ben Cohen
 * Copyright (c) 2022 Sjors Holtrop
 *
 */

#define _GNU_SOURCE

// The following comment and the redefinition of `open` and `openat` to
// include fnctl.h originally came from ldpfuse.h.
/*
  fcntl.h contains constant definitions that we need, but also `open`
  This causes conflicts as symbols with those names are also
  necessarily defined here. We therefore overwrite them using #define.
*/
#define open __renamed_open
#define stat64 __renamed_stat64
#include <fcntl.h>
#include <sys/stat.h>
#undef open
#undef stat64

#include <errno.h>
#include <libgen.h>
#include <unistd.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdbool.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <dirent.h>
#include <string.h>
#include <dlfcn.h>
#include <stdarg.h>
#include <string.h>
#include <ftw.h>


/******************************************************************************/

static __attribute__((unused)) const char *dbgsourcer_version = "dbgsourcer-0.0.1";

static const char *dbgsourcer_binary_name = NULL;
static const char *dbgsourcer_ld_preload_env_name = "LD_PRELOAD";

static bool dbgsourcer_debug = false;

static bool dbgsourcer_initialised = false;
static bool dbgsourcer_cleaned_up = false;

static char *dbgsourcer_command = NULL;
static size_t dbgsourcer_command_len = 0;
static size_t dbgsourcer_num_percents_in_command = 0;

static char *dbgsourcer_mountpoint = NULL;
static size_t dbgsourcer_mountpoint_length = -1;

static const char *dbgsourcer_mkdtemp_stem = ".dbgsourcer-";
static char *dbgsourcer_tempdir = NULL;

typedef int (*fn_open_t)(const char *pathname, int flags, ...);
static fn_open_t dbgsourcer_original_open = NULL;

typedef int (*fn_stat_t)(const char *path, struct stat *buf);
static fn_stat_t dbgsourcer_original_stat = NULL;


/******************************************************************************/

static void debug_printf(const char* format, ...)
{
    if (!dbgsourcer_debug)
    {
        return;
    }

    va_list args;

    va_start(args, format);
    fprintf(stderr, "dbgsourcer: ");
    vfprintf(stderr, format, args);
    va_end(args);
}


__attribute__((noreturn)) static void die(const char* format, ...)
{
    va_list args;

    va_start(args, format);
    fprintf(stderr, "dbgsourcer: error: ");
    vfprintf(stderr, format, args);
    va_end(args);

    fprintf(stderr, "\n");
    fflush(stderr);

    abort();
}


static void *malloc_or_die(size_t size)
{
    if (size == 0)
    {
        return NULL;
    }

    void *result = malloc(size);
    if (result == NULL)
    {
        die("malloc: failed to allocate %z bytes\n", size);
    }
    return result;
}


static bool does_directory_exist(const char *pathname)
{
    DIR *tempdir_check = opendir(pathname);
    if (tempdir_check == NULL)
    {
        return false;
    }

    bool result = tempdir_check != NULL;
    closedir(tempdir_check);
    return result;
}


static bool does_file_exist(const char *path)
{
    return access(path, F_OK) == 0;
}


static char *get_formatted_string(const char* format, ...)
{
    char *result = NULL;
    va_list args;

    va_start(args, format);
    vasprintf(&result, format, args);
    va_end(args);

    if (result == NULL)
    {
        die("can't allocate format string\n");
    }

    return result;
}


static void create_directories_at(const char *at, const char *path)
{
    char *full_path = get_formatted_string("%s/%s", at, path);

    // For each component of the combined path `full_path`, from `at`
    // until the end, if that directory does not already exist then
    // create it.  The directories in `at` already exist.
    size_t full_path_length = strlen(full_path) + 1;
    size_t pos = strlen(at);
    do
    {
        // For the first iteration, this skips over the '/' between
        // `at` and `path`.
        pos ++;

        if (full_path[pos] != '/' && full_path[pos] != '\0')
        {
            continue;
        }

        full_path[pos] = '\0';

        if (does_directory_exist(full_path))
        {
            debug_printf("directory '%s' exists\n", full_path);
        }
        else
        {
            debug_printf("creating directory '%s'\n", full_path);
            mkdir(full_path, 0700);
        }

        // This leaves `full_path_length` ending with '/' instead of
        // '\0' but we are not going to use it again after that.
        full_path[pos] = '/';
    }
    while (pos < full_path_length);

    free(full_path);
}


static void get_binary_name(void)
{
    Dl_info dlinfo;
    int rc = dladdr1(&get_binary_name, &dlinfo, NULL, 0);
    if (rc != 0)
    {
        char *dupname = strdup(dlinfo.dli_fname);
        dbgsourcer_binary_name = strdup(basename(dupname));
        free(dupname);
    }
    else
    {
        dbgsourcer_binary_name = "dbgsourcer.so";
        debug_printf("dladdr1() failed.  Assuming it is %s\n",
                     dbgsourcer_binary_name);
    }
}


static const char* get_current_process_name(void)
{
    return program_invocation_name;
}


// Return true if dbgsourcer should ignore this process, which it will do if
// the user sets $DBGSOURCER_TARGET_PROCESS_NAME and it matches the current
// process name.  Otherwise return false.
bool should_ignore_this_process(void)
{
    char *target_process_name = getenv("DBGSOURCER_TARGET_PROCESS_NAME");
    if (target_process_name == NULL)
    {
        debug_printf("$DBGSOURCER_TARGET_PROCESS_NAME is not set\n");
        return false;
    }

    const char *current_process_name = get_current_process_name();
    bool result = strcmp(current_process_name, target_process_name) != 0;
    if (result)
    {
        debug_printf("current process name '%s' does not match target process name '%s': ignoring this process\n",
                     current_process_name, target_process_name);
    }
    else
    {
        debug_printf("current process name '%s' matches target process name '%s'\n",
                     current_process_name, target_process_name);
    }
    return result;
}


/******************************************************************************/

static fn_open_t get_original_open(void)
{
    if (dbgsourcer_original_open == NULL)
    {
        dbgsourcer_original_open = (fn_open_t)dlsym(RTLD_NEXT, "open");
        if (dbgsourcer_original_open == NULL)
        {
            die("can't find open(): %s\n", dlerror());
        }
    }
    return dbgsourcer_original_open;
}


static fn_stat_t get_original_stat(void)
{
    if (dbgsourcer_original_stat == NULL)
    {
        dbgsourcer_original_stat = (fn_stat_t)dlsym(RTLD_NEXT, "stat");
        if (dbgsourcer_original_stat == NULL)
        {
            die("can't find stat(): %s\n", dlerror());
        }
    }
    return dbgsourcer_original_stat;
}


/******************************************************************************/

static void get_dbgsourcer_mountpoint(void)
{
    const char *env_path = getenv("DBGSOURCER_MOUNTPOINT");
    if (env_path == NULL)
    {
        die("dbgsourcer directory $DBGSOURCER_MOUNTPOINT not set\n");
    }
    if (!does_directory_exist(env_path))
    {
        die("$DBGSOURCER_MOUNTPOINT is set to '%s' but it is not a directory or does not exist\n", env_path);
    }

    dbgsourcer_mountpoint = canonicalize_file_name(env_path);
    debug_printf("$DBGSOURCER_MOUNTPOINT = '%s'\n", dbgsourcer_mountpoint);

    if (dbgsourcer_mountpoint[strlen(dbgsourcer_mountpoint) - 1] == '/')
    {
        die("canonicalize_file_name() returned directory path '%s' ending '/' (original path was '%s')\n", dbgsourcer_mountpoint, env_path);
    }

    dbgsourcer_mountpoint_length = strlen(dbgsourcer_mountpoint);
}


// Get the command to fetch the given file.  The caller must free the
// allocation.
static char *get_command_for_file(const char *filename, const char *tempdir_filename)
{
    // Estimate the size of the result string.
    size_t filename_len = strlen(filename);
    size_t tempdir_len = strlen(tempdir_filename);
    size_t max_path_len = filename_len > tempdir_len ? filename_len : tempdir_len;
    size_t max_result_len = dbgsourcer_command_len + dbgsourcer_num_percents_in_command * max_path_len;

    char *result = malloc_or_die(max_result_len);
    size_t result_pos = 0;
    bool seen_percent_S = false;
    bool seen_percent_D = false;
    for (size_t source_pos = 0; source_pos < dbgsourcer_command_len; source_pos ++)
    {
        if (dbgsourcer_command[source_pos] == '%')
        {
            source_pos ++;
            switch (dbgsourcer_command[source_pos])
            {
                case '%':
                    result[result_pos] = '%';
                    result_pos ++;
                    break;

                case 'S':
                    strncpy(result + result_pos, filename, max_result_len - result_pos);
                    result_pos += filename_len;
                    seen_percent_S = true;
                    break;

                case 'D':
                    strncpy(result + result_pos, tempdir_filename, max_result_len - result_pos);
                    result_pos += tempdir_len;
                    seen_percent_D = true;
                    break;

                default:
                    die("$DBGSOURCER_COMMAND contains unknown format character '%c'\n",
                        dbgsourcer_command[source_pos]);
            }
        }
        else
        {
            result[result_pos] = dbgsourcer_command[source_pos];
            result_pos ++;
        }
    }

    if (!seen_percent_S || !seen_percent_D)
    {
        die("$DBGSOURCER_COMMAND must use \"%%S\" and \"%%D\" each at least once\n");
    }

    debug_printf("command for file '%s' -> '%s' is '%s'\n",
                 filename, tempdir_filename, result);
    return result;
}


static void check_dbgsourcer_command(void)
{
    char *dbgsourcer_command_env = getenv("DBGSOURCER_COMMAND");
    if (dbgsourcer_command_env == NULL)
    {
        die("dbgsourcer command $DBGSOURCER_COMMAND not set\n");
    }
    dbgsourcer_command = strdup(dbgsourcer_command_env);

    debug_printf("$DBGSOURCER_COMMAND = '%s'\n", dbgsourcer_command);

    dbgsourcer_command_len = strlen(dbgsourcer_command);
    dbgsourcer_num_percents_in_command = 0;
    for (size_t pos = 0; pos < dbgsourcer_command_len; pos ++)
    {
        if (dbgsourcer_command[pos] == '%')
        {
            dbgsourcer_num_percents_in_command ++;
        }
    }

    // Call get_command_for_file() now to exit early if we cannot parse the
    // command string.
    free(get_command_for_file("", ""));
}


static void create_tempdir(void)
{
    char *tempdir_stem = getenv("DBGSOURCER_TEMPDIR");
    if (tempdir_stem == NULL)
    {
        tempdir_stem = "/tmp";
    }
    debug_printf("using tempdir = '%s'\n", tempdir_stem);

    if (!does_directory_exist(tempdir_stem))
    {
        die("opendir(%s) failed: %s!\n", tempdir_stem, strerror(errno));
    }

    char *tempdir_name
        = get_formatted_string("%s/%sXXXXXX",
                               tempdir_stem, dbgsourcer_mkdtemp_stem);

    // Permissions are 0700 so other users cannot see within.
    dbgsourcer_tempdir = mkdtemp(tempdir_name);

    if (dbgsourcer_tempdir == NULL)
    {
        die("mkdtemp(%s) failed: %s!\n", tempdir_name, strerror(errno));
    }

    debug_printf("created unique tempdir %s\n", dbgsourcer_tempdir);
}


static int ntfw_callback(const char *fpath, const struct stat *sb,
                         int typeflag, struct FTW *ftwbuf)
{
    // Safety check
    char *canonical_path = canonicalize_file_name(fpath);
    size_t dbgsourcer_tempdir_length = strlen(dbgsourcer_tempdir);
    if (strncmp(fpath, dbgsourcer_tempdir, dbgsourcer_tempdir_length) != 0)
    {
        die("ntfw_callback: refusing to delete file with unexpected path %s!\n",
            fpath);
    }
    free(canonical_path);

    if (typeflag != FTW_F && typeflag != FTW_DP)
    {
        die("ntfw_callback: unexpected typeflag %d!\n", typeflag);
    }

    debug_printf("ntfw_callback: deleting file %s\n", fpath);
    remove(fpath);

    return 0;
}


static void remove_tempdir(void)
{
    debug_printf("removing temp directory %s\n", dbgsourcer_tempdir);

    // Safety check
    if (strlen(dbgsourcer_tempdir) <= 1
        || strstr(dbgsourcer_tempdir, dbgsourcer_mkdtemp_stem) == NULL)
    {
        die("refusing to delete temp directory %s\n", dbgsourcer_tempdir);
    }

    // Perform a file tree walk within the temporary directory and delete
    // each file and subdirectory.
    //   FTW_DEPTH = call function for subdirectories before their parent
    //               directories.
    //   FTW_PHYS  = do not follow symbolic links
    //   FTW_MOUNT = do not cross mount points
    int rc = nftw(dbgsourcer_tempdir, &ntfw_callback, 10,
                  FTW_DEPTH | FTW_PHYS | FTW_MOUNT);
    if (rc != 0)
    {
        debug_printf("remove_tempdir: ntfw failed!\n");
    }
}


// Remove the current binary name, `dbgsourcer_binary_name`, from the given
// string.
static void remove_binary_name_from_ld_preload_list(char *ld_preload_list)
{
    size_t dbgsourcer_binary_name_length = strlen(dbgsourcer_binary_name);
    size_t ld_preload_list_length = strlen(ld_preload_list);

    // `ld_preload_list` is a set of library names, each terminated by ':',
    // ' ' or '\0'.  Check each one and remove the library.
    size_t number_of_times_found = 0;
    size_t source_offset = 0;
    size_t target_offset = 0;
    while (ld_preload_list[source_offset] != '\0')
    {
        size_t library_pathname_length = strcspn(ld_preload_list + source_offset, " :");
        debug_printf("found library, '%.*s'\n", library_pathname_length, ld_preload_list + source_offset);

        bool is_this_library = false;
        size_t compare_position = source_offset + library_pathname_length - dbgsourcer_binary_name_length;
        if (library_pathname_length >= dbgsourcer_binary_name_length
            && memcmp(ld_preload_list + compare_position,
                      dbgsourcer_binary_name,
                      dbgsourcer_binary_name_length) == 0)
        {
            is_this_library = true;
        }

        if (!is_this_library)
        {
            debug_printf("keeping this library\n");
            if (target_offset > 0)
            {
                ld_preload_list[target_offset] = ':';
                target_offset ++;
            }

            // This is a different library so copy the library pathname.
            memmove(ld_preload_list + target_offset,
                    ld_preload_list + source_offset,
                    library_pathname_length);
            target_offset += library_pathname_length;
        }
        else
        {
            debug_printf("removing this library\n");
            number_of_times_found ++;
        }

        source_offset += library_pathname_length;

        if (ld_preload_list[source_offset] == '\0')
        {
            break;
        }
        else if (ld_preload_list[source_offset] != ':'
                 && ld_preload_list[source_offset] != ' ')
        {
            die("found unexpected delimiter '%c'\n",
                ld_preload_list[source_offset]);
        }
        source_offset ++;
    }
    ld_preload_list[target_offset] = '\0';

    if (number_of_times_found != 1)
    {
        die("found library '%s' %d times (expected 1)\n",
            dbgsourcer_binary_name, number_of_times_found);
    }
    if (strlen(ld_preload_list) >= ld_preload_list_length)
    {
        die("New $%s '%s' is longer the the old one!\n",
            dbgsourcer_ld_preload_env_name, ld_preload_list);
    }
}


// $LD_PRELOAD is a space or colon-separated list of libraries to load before
// the process: see ld.so(8).
// We do not want the child processes to inherit this environment variable
// because they will also load this library and potentially break, so remove it
// from the list.
static void remove_from_ld_preload_list(void)
{
    char *ld_preload_list_env = getenv(dbgsourcer_ld_preload_env_name);
    if (ld_preload_list_env == NULL)
    {
        debug_printf("Environment variable $%s is not set, which is unexpected!\n",
                     dbgsourcer_ld_preload_env_name);
        return;
    }

    char *ld_preload_list = strdup(ld_preload_list_env);
    debug_printf("Old $%s = '%s'\n",
                 dbgsourcer_ld_preload_env_name, ld_preload_list);

    remove_binary_name_from_ld_preload_list(ld_preload_list);

    // If the list is now empty then unset $LD_PRELOAD, otherwise set it to the
    // new list.
    //
    // This does not work for certain programs such as `bash` (or other
    // libraries added to $LD_PRELOAD) that override `unsetenv()` and
    // `setenv()`.  If you need to a program that does this then replace the
    // `if`/`else` block below with the following statement to rewrite
    // the environment variable in place.
    //
    //   strcpy(getenv(dbgsourcer_ld_preload_env_name), new_ld_preload_list);
    //
    // For more deatils see
    //   https://stackoverflow.com/questions/3275015/ld-preload-affects-new-child-even-after-unsetenvld-preload
    if (ld_preload_list[0] == '\0')
    {
        int result = unsetenv(dbgsourcer_ld_preload_env_name);
        if (result != 0)
        {
            die("can't unsetenv(\"%s\"): %s",
                dbgsourcer_ld_preload_env_name, strerror(errno));
        }
        debug_printf("$%s unset\n", dbgsourcer_ld_preload_env_name);

        if (getenv(dbgsourcer_ld_preload_env_name) != NULL)
        {
            die("unset() did not work!\n");
        }
    }
    else
    {
        int result = setenv(dbgsourcer_ld_preload_env_name,
                            ld_preload_list, true);
        if (result != 0)
        {
            die("can't setenv(\"%s\"): %s\n",
                dbgsourcer_ld_preload_env_name, strerror(errno));
        }
        debug_printf("New $%s = '%s'\n",
                     dbgsourcer_ld_preload_env_name, ld_preload_list);
        char *new_ld_preload_list_env = getenv(dbgsourcer_ld_preload_env_name);
        if (new_ld_preload_list_env == NULL
            || strcmp(new_ld_preload_list_env, ld_preload_list) != 0)
        {
            die("setenv() did not work!\n");
        }
    }

    free(ld_preload_list);
}


static int run_command(const char *command)
{
    pid_t pid = fork();
    if (pid == -1)
    {
        die("fork failed: %s\n", strerror(errno));
    }
    else if (pid == 0)
    {
        // CHILD PROCESS

        const int stderr_fd = 2;
        const int stdout_fd = 1;

        if (!dbgsourcer_debug)
        {
            // Redirect output to /dev/null
            int null_fd = get_original_open()("/dev/null", O_RDWR);
            if (null_fd == -1)
            {
                die("open(\"/dev/null\") failed: %s\n", null_fd);
            }
            close(stderr_fd);
            close(stdout_fd);
            dup2(null_fd, stderr_fd);
            dup2(null_fd, stdout_fd);
            close(null_fd);
        }

        execl("/bin/sh", "sh", "-c", command, NULL);
        die("execl() failed: %s\n", strerror(errno));
    }

    // PARENT PROCESS

    int wstatus;
    pid_t waited_pid = waitpid(pid, &wstatus, 0);
    if (pid != waited_pid)
    {
        die("pid of fork was %d but pid returned by waitpid was %d\n", pid, waited_pid);
    }

    return wstatus;
}


/******************************************************************************/

// TODO: This should probably allow the command to distinguish between "file not
//       found" and other errors.
static int dbgsourcer_open_file_from_command(const char *pathname_in_dbgsourcer_mountpoint)
{
    char *pathname_in_tempdir
        = get_formatted_string("%s/%s", dbgsourcer_tempdir,
                               pathname_in_dbgsourcer_mountpoint);
    debug_printf("dbgsourcer_open_file_from_command: caching to '%s'\n",
                pathname_in_tempdir);

    if (!does_file_exist(pathname_in_tempdir))
    {
        char *pathname_in_dbgsourcer_mountpoint_copy
            = strdup(pathname_in_dbgsourcer_mountpoint);
        char *dirs_to_create = dirname(pathname_in_dbgsourcer_mountpoint_copy);
        create_directories_at(dbgsourcer_tempdir, dirs_to_create);
        free(pathname_in_dbgsourcer_mountpoint_copy);

        char *command = get_command_for_file(pathname_in_dbgsourcer_mountpoint,
                                             pathname_in_tempdir);
        debug_printf("fetch command is '%s'\n", command);
        int rc = run_command(command);
        debug_printf("fetch command return code: %d\n", rc);
        free(command);

        if (rc == -1)
        {
            debug_printf("system() failed: %s\n", strerror(errno));
            free(pathname_in_tempdir);
            errno = ENOMEM;
            return -1;
        }

        if (!WIFEXITED(rc) || WEXITSTATUS(rc) != 0)
        {
            debug_printf("command exited with signal or non-zero exit code (rc %d)\n", rc);
            unlink(pathname_in_tempdir);
            free(pathname_in_tempdir);
            errno = ENOENT;
            return -1;
        }
    }

    int fd = get_original_open()(pathname_in_tempdir, O_RDONLY);
    free(pathname_in_tempdir);
    return fd;
}


// If `path` is in `dbgsourcer_mountpoint` then return the relative path below
// that directory.  Otherwise return NULL.  The caller must free the allocation.
static char *get_path_in_dbgsourcer_mountpoint(const char *path)
{
    if (path == NULL)
    {
        debug_printf("get_path_in_dbgsourcer_mountpoint: path is NULL\n");
        return NULL;
    }
    if (*path == '\0')
    {
        debug_printf("get_path_in_dbgsourcer_mountpoint: path is ''\n");
        return NULL;
    }

    char *path_copy = strdup(path);
    char *path_search = path_copy;

    debug_printf("get_path_in_dbgsourcer_mountpoint: input path is '%s'\n",
                 path);
    while (strlen(path_search) > 1 && !does_directory_exist(path_search))
    {
        if (strlen(path_search) == 0 || strcmp(path_search, "..") == 0
            || strcmp(path_search, ".") == 0 || strcmp(path_search, "/") == 0)
        {
            // We reached the top directory of the relative or absolute path
            // (or something went horribly wrong).  In any case, it is not
            // in the dbgsourcer directory.
            // This assumes the program's current directory is not in
            // dbgsourcer_mountpoint.
            debug_printf("get_path_in_dbgsourcer_mountpoint: real directory reduced to path '%s'\n",
                        path_search);
            free(path_copy);
            return NULL;
        }

        path_search = dirname(path_search);
    }

    debug_printf("get_path_in_dbgsourcer_mountpoint: real directory reduced to path '%s'\n",
                path_search);

    char *canonical_path = canonicalize_file_name(path_search);
    if (canonical_path == NULL)
    {
        debug_printf("get_path_in_dbgsourcer_mountpoint: real directory canonical path is NULL\n");
        free(path_copy);
        return NULL;
    }

    debug_printf("get_path_in_dbgsourcer_mountpoint: real directory canonical path '%s'\n",
                canonical_path);

    if (strncmp(canonical_path, dbgsourcer_mountpoint,
                dbgsourcer_mountpoint_length) != 0
        || canonical_path[dbgsourcer_mountpoint_length] != '\0')
    {
        // The `canonical_path` has a directory part that starts with the same
        // characters as the `dbgsourcer_mountpoint` but sneakily has some more
        // characters.  So it is not the same as the dbgsourcer directory.
        debug_printf("get_path_in_dbgsourcer_mountpoint: canonical path is not in dbgsourcer_mountpoint\n");
        free(canonical_path);
        free(path_copy);
        return NULL;
    }

    // Remove the real directories from the start of `path`.
    char *path_in_dbgsourcer_mountpoint = NULL;
    if (strlen(path) > strlen(path_search))
    {
        path_in_dbgsourcer_mountpoint = strdup(path + strlen(path_search) + 1);
    }
    else
    {
        path_in_dbgsourcer_mountpoint = strdup("");
    }
    debug_printf("get_path_in_dbgsourcer_mountpoint: path in dbgsourcer_mountpoint is '%s'\n",
                path_in_dbgsourcer_mountpoint);

    free(canonical_path);
    free(path_copy);

    return path_in_dbgsourcer_mountpoint;
}


/******************************************************************************/

// Functions to override library calls.
// They are based on the override functions `open()`, etc., in ldpfuse.h,
// although somewhat modified.

static int dbgsourcer_open(const char *pathname, int flags, ...)
{
    debug_printf("dbgsourcer_open\n");

    int fd = -1;

    char *path_in_dbgsourcer_mountpoint = NULL;
    if (dbgsourcer_initialised)
    {
        path_in_dbgsourcer_mountpoint
            = get_path_in_dbgsourcer_mountpoint(pathname);
    }

    // Additional variadic arg `mode` is only supplied
    // when either of these bits are set
    if ((flags & O_CREAT) != 0 || (flags & O_TMPFILE) != 0)
    {
        va_list args;
        va_start(args, flags);
        mode_t mode = va_arg(args, mode_t);
        if (path_in_dbgsourcer_mountpoint == NULL)
        {
            fd = get_original_open()(pathname, flags, mode);
        }
        else
        {
            debug_printf("dbgsourcer_open: open '%s' with flags %d (not O_RDONLY)\n", pathname, flags);
            fd = -1;
            errno = EROFS;
        }
        va_end(args);
    }
    else
    {
        if (path_in_dbgsourcer_mountpoint == NULL)
        {
            fd = get_original_open()(pathname, flags);
        }
        else if ((flags &= ~O_CLOEXEC) == O_RDONLY)
        {
            fd = dbgsourcer_open_file_from_command(path_in_dbgsourcer_mountpoint);
            free(path_in_dbgsourcer_mountpoint);
        }
        else
        {
            debug_printf("dbgsourcer_open: open '%s' with flags %d (O_RDONLY)\n", pathname, flags);
            fd = -1;
            errno = EINVAL;
        }
    }

    debug_printf("fd result %d\n", fd);
    return fd;
}


static int dbgsourcer_stat(const char* restrict pathname,
                           struct stat* restrict statbuf)
{
    debug_printf("dbgsourcer_stat\n");

    int result = -1;

    char *path_in_dbgsourcer_mountpoint = NULL;
    if (dbgsourcer_initialised)
    {
        path_in_dbgsourcer_mountpoint
            = get_path_in_dbgsourcer_mountpoint(pathname);
    }

    if (path_in_dbgsourcer_mountpoint == NULL)
    {
        result = get_original_stat()(pathname, statbuf);
    }
    else
    {
        int fd = dbgsourcer_open_file_from_command(path_in_dbgsourcer_mountpoint);
        free(path_in_dbgsourcer_mountpoint);

        result = fstat(fd, statbuf);
        close(fd);
    }

    debug_printf("result %d\n", result);
    return result;
}



/******************************************************************************/

// These `__attribute__((alias(...)))` declarations are based on the
// declarations in from ldpfuse.h.
// This is probably a superset of what is required.  It will break on 32-bit
// Linux versions where open() and open64() are different functions with
// different signatures.
int __open(const char* pathname, int flags, ...)
    __attribute__((alias("dbgsourcer_open")));
int __open64(const char* pathname, int flags, ...)
    __attribute__((alias("dbgsourcer_open")));
int __open64_2(const char* pathname, int flags, ...)
    __attribute__((alias("dbgsourcer_open")));
int __open_2(const char* pathname, int flags, ...)
    __attribute__((alias("dbgsourcer_open")));
int __open_nocancel(const char* pathname, int flags, ...)
    __attribute__((alias("dbgsourcer_open")));
int open64(const char* pathname, int flags, ...)
    __attribute__((alias("dbgsourcer_open")));
int open(const char* pathname, int flags, ...)
    __attribute__((alias("dbgsourcer_open")));

int stat(const char *pathname, struct stat *statbuf)
    __attribute__((alias("dbgsourcer_stat")));
int stat64(const char *pathname, struct stat *statbuf)
    __attribute__((alias("dbgsourcer_stat")));


/******************************************************************************/

static void __attribute__((destructor)) dbgsourcer_cleanup(void)
{
    // Many programs will already have closed stderr and stdout at this point
    // so the `debug_printf()` output will not be printed.  Happily `gdb` and
    // `llvm` apparently do not do this.
    //
    // (Possible workaround: use `dup()` to save a copy of stdout and stderr.
    // Or save debug output to a file.  But this could possibly break other
    // programs that make assumptions about the numbers of open file
    // descriptors.)
    if (dbgsourcer_initialised && !dbgsourcer_cleaned_up)
    {
        dbgsourcer_cleaned_up = true;

        debug_printf("dbgsourcer_cleanup\n");

        remove_tempdir();

        free(dbgsourcer_mountpoint);
        free(dbgsourcer_tempdir);
        free(dbgsourcer_command);
    }
}


static void __attribute__((constructor)) dbgsourcer_init(void)
{
    dbgsourcer_debug = getenv("DBGSOURCER_DEBUG") != NULL;

    if (getenv("DBGSOURCER_NO_INIT") != NULL)
    {
        // Skip init.  Used for testing.
        return;
    }

    if (should_ignore_this_process())
    {
        return;
    }

    get_binary_name();
    debug_printf("dbgsourcer_init for %s\n", dbgsourcer_binary_name);

    remove_from_ld_preload_list();

    get_dbgsourcer_mountpoint();
    check_dbgsourcer_command();
    create_tempdir();
    atexit(dbgsourcer_cleanup);

    dbgsourcer_initialised = true;
}
