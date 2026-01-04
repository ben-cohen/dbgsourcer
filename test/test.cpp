/*
 * test.cpp: Test suite for dbgsourcer using gtest.
 *
 * This test uses relative paths and expects its current directory to be
 * the `test/` directory.
 */

#include <gtest/gtest.h>

#include <cstdio>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <array>
#include <filesystem>
#include <regex>
#include <optional>
#include <functional>
#include <fmt/format.h>

const std::string libraryPath = "../dbgsourcer.so";
const std::string relativeMountpointPath = "mnt";
const std::string tempDirectoryLocation = "/tmp";
std::string tempDirectory;

const std::string setLdPreload = "LD_PRELOAD=" + libraryPath;
const std::string setMountpoint = "DBGSOURCER_MOUNTPOINT=" + relativeMountpointPath;
const std::string setCommandEcho = "DBGSOURCER_COMMAND='echo %S > %D'";
const std::string setTempDir = "DBGSOURCER_TEMPDIR=/var/tmp";
const std::string setDebug = "DBGSOURCER_DEBUG=1";


bool doesStringContain(const std::string& string, const std::string& search)
{
    return string.find(search) != std::string::npos;
}


std::string
runCommandAndReturnStdoutAndStderrAndStatus(const std::string& command,
                                            int& status)
{
    std::string commandWithRedirect = fmt::format("{} 2>&1", command);

    std::array<char, 128> buffer;
    std::string result;
    FILE *pipe = popen(commandWithRedirect.c_str(), "r");

    if (!pipe) {
        throw std::runtime_error("popen() failed!");
    }
    while (fgets(buffer.data(), static_cast<int>(buffer.size()), pipe)
           != nullptr) {
        result += buffer.data();
    }

    status = pclose(pipe);
    return result;
}


std::string
runCommandAndReturnStdoutAndStderr(const std::string& command)
{
    int status;
    std::string result
        = runCommandAndReturnStdoutAndStderrAndStatus(command, status);

    EXPECT_TRUE(WIFEXITED(status));
    EXPECT_EQ(WEXITSTATUS(status), 0);

    return result;
}


std::vector<std::string>
getMatchingLinesFromMultilineString(const std::string& input,
                                    const std::string& searchRegexp)
{
    std::stringstream stream(input);
    std::vector<std::string> result;
    std::regex regex(searchRegexp);
    std::string line;

    while (std::getline(stream, line))
    {
        if (std::regex_search(line, regex))
        {
            result.push_back(line);
        }
    }

    return result;
}


TEST(debug_variable, enabled)
{
    std::string command = fmt::format("{} {} {} {} /usr/bin/env",
                                      setLdPreload,
                                      setDebug,
                                      setMountpoint,
                                      setCommandEcho);
    std::string output = runCommandAndReturnStdoutAndStderr(command);

    EXPECT_TRUE(doesStringContain(output, "dbgsourcer: dbgsourcer_init for"));
}


TEST(debug_variable, disabled)
{
    std::string command = fmt::format("{} {} {} /usr/bin/env",
                                      setLdPreload,
                                      setMountpoint,
                                      setCommandEcho);
    std::string output = runCommandAndReturnStdoutAndStderr(command);

    EXPECT_FALSE(doesStringContain(output, "dbgsourcer: dbgsourcer_init for"));
}


TEST(get_binary_name, default_name)
{
    std::string command = fmt::format("{} {} {} {} /usr/bin/env",
                                      setLdPreload,
                                      setDebug,
                                      setMountpoint,
                                      setCommandEcho);
    std::string output = runCommandAndReturnStdoutAndStderr(command);

    EXPECT_TRUE(doesStringContain(output, "dbgsourcer: dbgsourcer_init for dbgsourcer.so"));
}


TEST(get_binary_name, other_name)
{
    std::string name = tempDirectory + "/some_other.name";
    std::string command = fmt::format("{} {} {} {} /usr/bin/env",
                                      "LD_PRELOAD=" + name,
                                      setDebug,
                                      setMountpoint,
                                      setCommandEcho);

    std::filesystem::remove(name);
    std::filesystem::copy(libraryPath, name);
    std::string output = runCommandAndReturnStdoutAndStderr(command);
    std::filesystem::remove(name);

    EXPECT_TRUE(doesStringContain(output,
                                  "dbgsourcer: dbgsourcer_init for some_other.name"));
}


TEST(LD_PRELOAD_variable, unset_simple)
{
    std::string command = fmt::format("{} {} {} /usr/bin/env",
                                      setLdPreload,
                                      setMountpoint,
                                      setCommandEcho);
    std::string output = runCommandAndReturnStdoutAndStderr(command);

    EXPECT_FALSE(doesStringContain(output, "LD_PRELOAD=../dbgsourcer.so"));
    EXPECT_TRUE(doesStringContain(output, "DBGSOURCER_MOUNTPOINT=mnt"));
    EXPECT_TRUE(doesStringContain(output, "DBGSOURCER_COMMAND=echo %S > %D"));
}


TEST(LD_PRELOAD_variable, unset_simple_child)
{
    // This leaks a tempdir because `env` exits by exec() into the next
    // process rather than calling exit().
    std::string command = fmt::format("{} {} {} /usr/bin/env /usr/bin/env",
                                      setLdPreload,
                                      setMountpoint,
                                      setCommandEcho);
    std::string output = runCommandAndReturnStdoutAndStderr(command);

    EXPECT_FALSE(doesStringContain(output, "LD_PRELOAD=../dbgsourcer.so"));
    EXPECT_TRUE(doesStringContain(output, "DBGSOURCER_MOUNTPOINT=mnt"));
    EXPECT_TRUE(doesStringContain(output, "DBGSOURCER_COMMAND=echo %S > %D"));
}


TEST(LD_PRELOAD_variable, unset_other_library_before)
{
    std::string command = fmt::format("{} {} {} /usr/bin/env",
                                      "LD_PRELOAD=libfoo:../dbgsourcer.so",
                                      setMountpoint,
                                      setCommandEcho);
    std::string output = runCommandAndReturnStdoutAndStderr(command);

    EXPECT_FALSE(doesStringContain(output,
                                   "LD_PRELOAD=libfoo:../dbgsourcer.so"));
    EXPECT_TRUE(doesStringContain(output, "LD_PRELOAD=libfoo"));
    EXPECT_TRUE(doesStringContain(output, "DBGSOURCER_MOUNTPOINT=mnt"));
    EXPECT_TRUE(doesStringContain(output, "DBGSOURCER_COMMAND=echo %S > %D"));
}


TEST(LD_PRELOAD_variable, unset_other_library_after)
{
    std::string command = fmt::format("{} {} {} /usr/bin/env",
                                      "LD_PRELOAD=../dbgsourcer.so:libbar",
                                      setMountpoint,
                                      setCommandEcho);
    std::string output = runCommandAndReturnStdoutAndStderr(command);

    EXPECT_FALSE(doesStringContain(output,
                                   "LD_PRELOAD=../dbgsourcer.so:libbar"));
    EXPECT_TRUE(doesStringContain(output, "LD_PRELOAD=libbar"));
    EXPECT_TRUE(doesStringContain(output, "DBGSOURCER_MOUNTPOINT=mnt"));
    EXPECT_TRUE(doesStringContain(output, "DBGSOURCER_COMMAND=echo %S > %D"));
}


TEST(LD_PRELOAD_variable, unset_other_library_both)
{
    std::string command = fmt::format("{} {} {} /usr/bin/env",
                                      "LD_PRELOAD=libfoo:../dbgsourcer.so:libbar",
                                      setMountpoint,
                                      setCommandEcho);
    std::string output = runCommandAndReturnStdoutAndStderr(command);

    EXPECT_FALSE(doesStringContain(output,
                                   "LD_PRELOAD=libfoo:../dbgsourcer.so:libbar"));
    EXPECT_TRUE(doesStringContain(output, "LD_PRELOAD=libfoo:libbar"));
    EXPECT_TRUE(doesStringContain(output, "DBGSOURCER_MOUNTPOINT=mnt"));
    EXPECT_TRUE(doesStringContain(output, "DBGSOURCER_COMMAND=echo %S > %D"));
}


TEST(LD_PRELOAD_variable, unset_other_library_both_spacedelim)
{
    std::string command = fmt::format("{} {} {} /usr/bin/env",
                                      "LD_PRELOAD='libfoo ../dbgsourcer.so libbar'",
                                      setMountpoint,
                                      setCommandEcho);
    std::string output = runCommandAndReturnStdoutAndStderr(command);

    EXPECT_FALSE(doesStringContain(output,
                                   "LD_PRELOAD=libfoo ../dbgsourcer.so libbar"));
    EXPECT_TRUE(doesStringContain(output, "LD_PRELOAD=libfoo:libbar"));
    EXPECT_TRUE(doesStringContain(output, "DBGSOURCER_MOUNTPOINT=mnt"));
    EXPECT_TRUE(doesStringContain(output, "DBGSOURCER_COMMAND=echo %S > %D"));
}


TEST(tempdir_removal, empty)
{
    std::string command = fmt::format("{} {} {} {} /usr/bin/env",
                                      setLdPreload,
                                      setDebug,
                                      setMountpoint,
                                      setCommandEcho);
    std::string output = runCommandAndReturnStdoutAndStderr(command);
    std::vector<std::string> matches
        = getMatchingLinesFromMultilineString(output, "created unique tempdir");

    EXPECT_EQ(matches.size(), 1U);

    std::string tempdir = matches[0];
    while (tempdir.back() == ' ')
    {
        (void) tempdir.pop_back();
    }
    tempdir.erase(0, tempdir.rfind(' ') + 1);

    EXPECT_FALSE(std::filesystem::exists(tempdir));
    EXPECT_TRUE(std::filesystem::exists(std::filesystem::path(tempdir).parent_path()));
}


TEST(tempdir_removal, simple)
{
    std::string fileList = fmt::format("{0}/a "
                                       "{0}/subdir/b "
                                       "{0}/more/sub/directories/c "
                                       "{0}/ƔФՀछಝႴ/け강㌗裸/ﮒכֿ",
                                       relativeMountpointPath);
    std::string command = fmt::format("{} {} {} {} cat {}",
                                      setLdPreload,
                                      setDebug,
                                      setMountpoint,
                                      setCommandEcho,
                                      fileList);
    std::string output = runCommandAndReturnStdoutAndStderr(command);
    std::vector<std::string> matches
        = getMatchingLinesFromMultilineString(output, "created unique tempdir");

    EXPECT_EQ(matches.size(), 1U);

    std::string tempdir = matches[0];
    while (tempdir.back() == ' ')
    {
        (void) tempdir.pop_back();
    }
    tempdir.erase(0, tempdir.rfind(' ') + 1);

    EXPECT_FALSE(std::filesystem::exists(tempdir));
    EXPECT_TRUE(std::filesystem::exists(std::filesystem::path(tempdir).parent_path()));
}


TEST(tempdir_removal, many_files)
{
    std::string fileList;
    for (char i = 'a'; i <= 'z'; i ++)
    {
        for (char j = 'a'; j <= 'z'; j ++)
        {
            fileList += fmt::format(" {}/{}/{}/f", relativeMountpointPath, i, j);
        }
    }

    std::string command = fmt::format("{} {} {} {} cat{}",
                                      setLdPreload,
                                      setDebug,
                                      setMountpoint,
                                      setCommandEcho,
                                      fileList);
    std::string output = runCommandAndReturnStdoutAndStderr(command);
    std::vector<std::string> matches
        = getMatchingLinesFromMultilineString(output, "created unique tempdir");

    EXPECT_EQ(matches.size(), 1U);

    std::string tempdir = matches[0];
    while (tempdir.back() == ' ')
    {
        (void) tempdir.pop_back();
    }
    tempdir.erase(0, tempdir.rfind(' ') + 1);

    EXPECT_FALSE(std::filesystem::exists(tempdir));
    EXPECT_TRUE(std::filesystem::exists(std::filesystem::path(tempdir).parent_path()));
}


TEST(returned_files, command_returns_error_all)
{
    const std::string setCommandError = "DBGSOURCER_COMMAND='exit 123 && echo %S > %D'";
    std::string fileList = fmt::format("{0}/a "
                                       "{0}/subdir/b",
                                       relativeMountpointPath);
    std::string command = fmt::format("{} {} {} cat {}",
                                      setLdPreload,
                                      setMountpoint,
                                      setCommandError,
                                      fileList);
    int status;
    std::string output =
        runCommandAndReturnStdoutAndStderrAndStatus(command, status);

    std::string expectation = fmt::format("cat: {0}/a: No such file or directory\n"
                                          "cat: {0}/subdir/b: No such file or directory\n",
                                          relativeMountpointPath);
    EXPECT_EQ(output, expectation);
    EXPECT_TRUE(WIFEXITED(status));
    EXPECT_EQ(WEXITSTATUS(status), 1);
}


TEST(returned_files, command_returns_error_one)
{
    const std::string setCommandErrorIfA
        = "DBGSOURCER_COMMAND='if [ \"$(basename %S)\" = 'a' ] ; then exit 123 ; else echo %S > %D ; fi'";
    std::string fileList = fmt::format("{0}/a "
                                       "{0}/subdir/b",
                                       relativeMountpointPath);
    std::string command = fmt::format("{} {} {} cat {}",
                                      setLdPreload,
                                      setMountpoint,
                                      setCommandErrorIfA,
                                      fileList);
    int status;
    std::string output =
        runCommandAndReturnStdoutAndStderrAndStatus(command, status);

    std::string expectation = fmt::format("cat: {0}/a: No such file or directory\n"
                                          "subdir/b\n",
                                          relativeMountpointPath);
    EXPECT_EQ(output, expectation);
    EXPECT_TRUE(WIFEXITED(status));
    EXPECT_EQ(WEXITSTATUS(status), 1);
}


TEST(returned_files, simple)
{
    std::string fileList = fmt::format("{0}/a "
                                       "{0}/subdir/b "
                                       "{0}/more/sub/directories/c "
                                       "{0}/ƔФՀछಝႴ/け강㌗裸/ﮒכֿ",
                                       relativeMountpointPath);
    std::string command = fmt::format("{} {} {} cat {}",
                                      setLdPreload,
                                      setMountpoint,
                                      setCommandEcho,
                                      fileList);
    std::string output = runCommandAndReturnStdoutAndStderr(command);

    std::string expectation = "a\n"
                              "subdir/b\n"
                              "more/sub/directories/c\n"
                              "ƔФՀछಝႴ/け강㌗裸/ﮒכֿ\n";
    EXPECT_EQ(output, expectation);
}


TEST(returned_files, with_repeats)
{
    std::string fileList = fmt::format("{0}/a "
                                       "{0}/subdir/b "
                                       "{0}/more/sub/directories/c "
                                       "{0}/subdir/b "
                                       "{0}/ƔФՀछಝႴ/け강㌗裸/ﮒכֿ "
                                       "{0}/ƔФՀछಝႴ/け강㌗裸/ﮒכֿ "
                                       "{0}/a",
                                       relativeMountpointPath);
    std::string command = fmt::format("{} {} {} cat {}",
                                      setLdPreload,
                                      setMountpoint,
                                      setCommandEcho,
                                      fileList);
    std::string output = runCommandAndReturnStdoutAndStderr(command);

    std::string expectation = "a\n"
                              "subdir/b\n"
                              "more/sub/directories/c\n"
                              "subdir/b\n"
                              "ƔФՀछಝႴ/け강㌗裸/ﮒכֿ\n"
                              "ƔФՀछಝႴ/け강㌗裸/ﮒכֿ\n"
                              "a\n";
    EXPECT_EQ(output, expectation);
}


TEST(returned_files, many_files)
{
    std::string fileList;
    std::string expectation;
    for (char i = 'a'; i <= 'z'; i ++)
    {
        for (char j = 'a'; j <= 'z'; j ++)
        {
            fileList += fmt::format(" {}/{}/{}/f", relativeMountpointPath, i, j);
            expectation += fmt::format("{}/{}/f\n", i, j);
        }
    }

    std::string command = fmt::format("{} {} {} cat{}",
                                      setLdPreload,
                                      setMountpoint,
                                      setCommandEcho,
                                      fileList);
    std::string output = runCommandAndReturnStdoutAndStderr(command);

    EXPECT_EQ(output, expectation);
}


TEST(returned_files, big_file)
{
    // 80MiB
    const size_t numRepeats = 10000000;
    const std::string name = "bigfile";
    const std::string setCommandBigFile
        = fmt::format("DBGSOURCER_COMMAND='yes %S | head -{} > %D'", numRepeats);
    std::string command = fmt::format("{} {} {} cat {}/{}",
                                      setLdPreload,
                                      setMountpoint,
                                      setCommandBigFile,
                                      relativeMountpointPath,
                                      name);
    std::string output = runCommandAndReturnStdoutAndStderr(command);

    std::string expectation;
    expectation.reserve(numRepeats * (name.size() + 1));
    for (size_t i = 0; i < numRepeats; i ++)
    {
        expectation += name + "\n";
    }

    // If it goes wrong, don't print 80MiB of failure, but do print some hints.
    EXPECT_TRUE(output == expectation);
    EXPECT_EQ(output.substr(0, 20), expectation.substr(0, 20));
    EXPECT_EQ(output.substr(output.size() - 21, 20),
              expectation.substr(expectation.size() - 21, 20));
    EXPECT_EQ(output.size(), expectation.size());
}


TEST(returned_files, dots)
{
    std::string fileList = fmt::format("{0}/subdir/../a "
                                       "{0}/more/sub/../directories/b "
                                       "{0}/too/../../many/dots/c",
                                       relativeMountpointPath);
    std::string command = fmt::format("{} {} {} cat {}",
                                      setLdPreload,
                                      setMountpoint,
                                      setCommandEcho,
                                      fileList);
    std::string output = runCommandAndReturnStdoutAndStderr(command);

    // TODO: dbgsourcer should probably give an error if the path has too many
    //       ".." components and ascends out of the relative directory.
    std::string expectation = "subdir/../a\n"
                              "more/sub/../directories/b\n" 
                              "too/../../many/dots/c\n";
    EXPECT_EQ(output, expectation);
}


TEST(arguments, missing_command)
{
    std::string command = fmt::format("{} {} /usr/bin/env",
                                      setLdPreload,
                                      setMountpoint);
    int status;
    std::string output =
        runCommandAndReturnStdoutAndStderrAndStatus(command, status);

    EXPECT_TRUE(doesStringContain(output, "error: dbgsourcer command $DBGSOURCER_COMMAND not set"));
    EXPECT_FALSE(doesStringContain(output, "LD_PRELOAD"));
    EXPECT_TRUE(WIFEXITED(status));
    EXPECT_EQ(WEXITSTATUS(status), 134);
}


TEST(arguments, missing_mountpoint)
{
    std::string command = fmt::format("{} {} /usr/bin/env",
                                      setLdPreload,
                                      setCommandEcho);
    int status;
    std::string output =
        runCommandAndReturnStdoutAndStderrAndStatus(command, status);

    EXPECT_TRUE(doesStringContain(output, "error: dbgsourcer directory $DBGSOURCER_MOUNTPOINT not set"));
    EXPECT_FALSE(doesStringContain(output, "LD_PRELOAD"));
    EXPECT_TRUE(WIFEXITED(status));
    EXPECT_EQ(WEXITSTATUS(status), 134);
}


TEST(mountpoint, non_existent)
{
    std::string command = fmt::format("{} {} {} /usr/bin/env",
                                      setLdPreload,
                                      "DBGSOURCER_MOUNTPOINT=nonexistent",
                                      setCommandEcho);
    int status;
    std::string output =
        runCommandAndReturnStdoutAndStderrAndStatus(command, status);

    EXPECT_TRUE(doesStringContain(output, "error: $DBGSOURCER_MOUNTPOINT is set to 'nonexistent' but it is not a directory or does not exist"));
    EXPECT_FALSE(doesStringContain(output, "LD_PRELOAD"));
    EXPECT_TRUE(WIFEXITED(status));
    EXPECT_EQ(WEXITSTATUS(status), 134);
}


TEST(mountpoint, no_permission)
{
    std::string dirPath = tempDirectory + "/no_permission";
    std::filesystem::remove(dirPath);
    std::filesystem::create_directory(dirPath);
    std::filesystem::permissions(dirPath, std::filesystem::perms::none);

    std::string command = fmt::format("{} {} {} /usr/bin/env",
                                      setLdPreload,
                                      "DBGSOURCER_MOUNTPOINT=" + dirPath,
                                      setCommandEcho);
    int status;
    std::string output =
        runCommandAndReturnStdoutAndStderrAndStatus(command, status);

    EXPECT_TRUE(doesStringContain(output, "error: $DBGSOURCER_MOUNTPOINT is set to '" + dirPath + "' but it is not a directory or does not exist"));
    EXPECT_FALSE(doesStringContain(output, "LD_PRELOAD"));
    EXPECT_TRUE(WIFEXITED(status));
    EXPECT_EQ(WEXITSTATUS(status), 134);
}


TEST(mountpoint, absolute)
{
    std::string currentDirectory = std::filesystem::current_path();
    std::string setAbsoluteMountpoint
        = "DBGSOURCER_MOUNTPOINT=" + currentDirectory + "/" + relativeMountpointPath;
    std::string command = fmt::format("{} {} {} {} /usr/bin/env",
                                      setLdPreload,
                                      setDebug,
                                      setAbsoluteMountpoint,
                                      setCommandEcho);
    std::string output = runCommandAndReturnStdoutAndStderr(command);

    std::vector<std::string> matches
        = getMatchingLinesFromMultilineString(output, "\\$DBGSOURCER_MOUNTPOINT = '.*'");
    EXPECT_EQ(matches.size(), 1U);
    const std::string& line = matches[0];

    std::regex mountpointRegexp("\\$DBGSOURCER_MOUNTPOINT = '(.*)'");
    std::smatch mountpointMatch;
    bool found = std::regex_search(line, mountpointMatch, mountpointRegexp);
    ASSERT_TRUE(found);

    // The first match is the whole regex and the second is the part in parentheses.
    ASSERT_TRUE(mountpointMatch.size() == 2);
    std::string mountpointFromDebug = mountpointMatch[1];
    EXPECT_TRUE(std::filesystem::equivalent(relativeMountpointPath, mountpointFromDebug));
}


TEST(mountpoint, relative)
{
    std::string currentDirectoryName = std::filesystem::current_path().filename();
    std::string setRelativeMountpoint
        = "DBGSOURCER_MOUNTPOINT=../test/" + relativeMountpointPath;
    std::string command = fmt::format("{} {} {} {} /usr/bin/env",
                                      setLdPreload,
                                      setDebug,
                                      setRelativeMountpoint,
                                      setCommandEcho);
    std::string output = runCommandAndReturnStdoutAndStderr(command);

    std::vector<std::string> matches
        = getMatchingLinesFromMultilineString(output, "\\$DBGSOURCER_MOUNTPOINT = '.*'");
    EXPECT_EQ(matches.size(), 1U);
    const std::string& line = matches[0];

    std::regex mountpointRegexp("\\$DBGSOURCER_MOUNTPOINT = '(.*)'");
    std::smatch mountpointMatch;
    bool found = std::regex_search(line, mountpointMatch, mountpointRegexp);
    ASSERT_TRUE(found);

    // The first match is the whole regex and the second is the part in parentheses.
    ASSERT_TRUE(mountpointMatch.size() == 2);
    std::string mountpointFromDebug = mountpointMatch[1];
    EXPECT_TRUE(std::filesystem::equivalent(relativeMountpointPath, mountpointFromDebug));
}


TEST(command, no_format_directives)
{
    std::string setCommandEchoNoBrackets = "DBGSOURCER_COMMAND='echo something'";
    std::string command = fmt::format("{} {} {} /usr/bin/env",
                                      setLdPreload,
                                      setMountpoint,
                                      setCommandEchoNoBrackets);
    int status;
    std::string output =
        runCommandAndReturnStdoutAndStderrAndStatus(command, status);

    EXPECT_TRUE(doesStringContain(output, "$DBGSOURCER_COMMAND must use \"%S\" and \"%D\" each at least once"));
    EXPECT_FALSE(doesStringContain(output, "LD_PRELOAD"));
    EXPECT_TRUE(WIFEXITED(status));
    EXPECT_EQ(WEXITSTATUS(status), 134);
}


TEST(command, no_S_directive)
{
    std::string setCommandEchoNoBrackets = "DBGSOURCER_COMMAND='echo something %S'";
    std::string command = fmt::format("{} {} {} /usr/bin/env",
                                      setLdPreload,
                                      setMountpoint,
                                      setCommandEchoNoBrackets);
    int status;
    std::string output =
        runCommandAndReturnStdoutAndStderrAndStatus(command, status);

    EXPECT_TRUE(doesStringContain(output, "$DBGSOURCER_COMMAND must use \"%S\" and \"%D\" each at least once"));
    EXPECT_FALSE(doesStringContain(output, "LD_PRELOAD"));
    EXPECT_TRUE(WIFEXITED(status));
    EXPECT_EQ(WEXITSTATUS(status), 134);
}


TEST(command, no_D_directive)
{
    std::string setCommandEchoNoBrackets = "DBGSOURCER_COMMAND='echo something %D'";
    std::string command = fmt::format("{} {} {} /usr/bin/env",
                                      setLdPreload,
                                      setMountpoint,
                                      setCommandEchoNoBrackets);
    int status;
    std::string output =
        runCommandAndReturnStdoutAndStderrAndStatus(command, status);

    EXPECT_TRUE(doesStringContain(output, "$DBGSOURCER_COMMAND must use \"%S\" and \"%D\" each at least once"));
    EXPECT_FALSE(doesStringContain(output, "LD_PRELOAD"));
    EXPECT_TRUE(WIFEXITED(status));
    EXPECT_EQ(WEXITSTATUS(status), 134);
}


TEST(command, repeated_format_directives)
{
    std::string setCommandEchoMultiBrackets = "DBGSOURCER_COMMAND='echo %S %D %S %D'";
    std::string command = fmt::format("{} {} {} /usr/bin/env",
                                      setLdPreload,
                                      setMountpoint,
                                      setCommandEchoMultiBrackets);
    std::string output =
        runCommandAndReturnStdoutAndStderr(command);

    EXPECT_FALSE(doesStringContain(output, "$DBGSOURCER_COMMAND must use \"%S\" and \"%D\" each at least once"));
    EXPECT_FALSE(doesStringContain(output, "LD_PRELOAD"));
}


TEST(target_process_name, not_set)
{
    std::string command = fmt::format("{} {} {} {} /usr/bin/env /usr/bin/cat mnt/foo",
                                      setLdPreload,
                                      setDebug,
                                      setMountpoint,
                                      setCommandEcho);
    int status;
    std::string output =
        runCommandAndReturnStdoutAndStderrAndStatus(command, status);

    EXPECT_TRUE(doesStringContain(output, "dbgsourcer: $DBGSOURCER_TARGET_PROCESS_NAME is not set"));
    EXPECT_TRUE(doesStringContain(output, "dbgsourcer: dbgsourcer_init for dbgsourcer.so"));
    EXPECT_TRUE(doesStringContain(output, "/usr/bin/cat: mnt/foo: No such file or directory"));
    EXPECT_TRUE(WIFEXITED(status));
    EXPECT_EQ(WEXITSTATUS(status), 1);
}


TEST(target_process_name, not_matched)
{
    std::string setTargetProcessName = "DBGSOURCER_TARGET_PROCESS_NAME=/usr/bin/false";
    std::string command = fmt::format("{} {} {} {} {} /usr/bin/env /usr/bin/cat mnt/foo",
                                      setLdPreload,
                                      setDebug,
                                      setMountpoint,
                                      setCommandEcho,
                                      setTargetProcessName);
    int status;
    std::string output =
        runCommandAndReturnStdoutAndStderrAndStatus(command, status);

    EXPECT_TRUE(doesStringContain(output, "dbgsourcer: current process name '/usr/bin/env' does not match target process name '/usr/bin/false': ignoring this process"));
    EXPECT_TRUE(doesStringContain(output, "dbgsourcer: current process name '/usr/bin/cat' does not match target process name '/usr/bin/false': ignoring this process"));
    EXPECT_FALSE(doesStringContain(output, "dbgsourcer: dbgsourcer_init for dbgsourcer.so"));
    EXPECT_TRUE(doesStringContain(output, "/usr/bin/cat: mnt/foo: No such file or directory"));
    EXPECT_TRUE(WIFEXITED(status));
    EXPECT_EQ(WEXITSTATUS(status), 1);
}


TEST(target_process_name, first_process)
{
    std::string setTargetProcessName = "DBGSOURCER_TARGET_PROCESS_NAME=/usr/bin/env";
    std::string command = fmt::format("{} {} {} {} {} /usr/bin/env /usr/bin/cat mnt/foo",
                                      setLdPreload,
                                      setDebug,
                                      setMountpoint,
                                      setCommandEcho,
                                      setTargetProcessName);
    int status;
    std::string output =
        runCommandAndReturnStdoutAndStderrAndStatus(command, status);

    EXPECT_TRUE(doesStringContain(output, "dbgsourcer: current process name '/usr/bin/env' matches target process name '/usr/bin/env"));
    EXPECT_TRUE(doesStringContain(output, "dbgsourcer: dbgsourcer_init for dbgsourcer.so"));
    EXPECT_FALSE(doesStringContain(output, "dbgsourcer: current process name '/usr/bin/cat'"));
    EXPECT_TRUE(doesStringContain(output, "/usr/bin/cat: mnt/foo: No such file or directory"));
    EXPECT_TRUE(WIFEXITED(status));
    EXPECT_EQ(WEXITSTATUS(status), 1);
}


TEST(target_process_name, second_process)
{
    std::string setTargetProcessName = "DBGSOURCER_TARGET_PROCESS_NAME=/usr/bin/cat";
    std::string command = fmt::format("{} {} {} {} {} /usr/bin/env /usr/bin/cat mnt/foo",
                                      setLdPreload,
                                      setDebug,
                                      setMountpoint,
                                      setCommandEcho,
                                      setTargetProcessName);
    std::string output = runCommandAndReturnStdoutAndStderr(command);

    EXPECT_TRUE(doesStringContain(output, "dbgsourcer: current process name '/usr/bin/env' does not match target process name '/usr/bin/cat': ignoring this process"));
    EXPECT_TRUE(doesStringContain(output, "dbgsourcer: current process name '/usr/bin/cat' matches target process name '/usr/bin/cat"));
    EXPECT_TRUE(doesStringContain(output, "dbgsourcer: dbgsourcer_init for dbgsourcer.so"));
    EXPECT_FALSE(doesStringContain(output, "/usr/bin/cat: mnt/foo: No such file or directory"));
    EXPECT_TRUE(doesStringContain(output, "\nfoo\n"));
}


// Check that gdb really cannot find the source code unless we help it.
TEST(gdb, source_moved_main_without_source)
{
    std::string debuggerCommand
        = "gdb demo/build/testprog --iex 'set style enabled off' --ex 'list main' --ex 'quit'";
    std::string setCommandGetSource
        = "DBGSOURCER_COMMAND='cat demo/src/%S > %D'";
    std::string command = fmt::format("{} {} {} {}",
                                      setLdPreload,
                                      setMountpoint,
                                      setCommandGetSource,
                                      debuggerCommand);
    std::string output = runCommandAndReturnStdoutAndStderr(command);

    EXPECT_TRUE(doesStringContain(output, "GNU gdb"));
    EXPECT_TRUE(doesStringContain(output, "Reading symbols from demo/build/testprog"));
    EXPECT_TRUE(doesStringContain(output, "not-src/testprog.c: No such file or directory"));
    EXPECT_FALSE(doesStringContain(output, "5\tint main()"));
    EXPECT_FALSE(doesStringContain(output, "7\t    printf(\"The answer is %d.\\n\", get_answer(2, 3, 9));"));
    EXPECT_FALSE(doesStringContain(output, "9\t    return 0;"));
}


// Check that gdb shows the source code if we give it the correct path directly (not using dbgsourcer).
TEST(gdb, source_moved_main_with_real_path)
{
    std::string debuggerCommand
        = "gdb demo/build/testprog --iex 'set style enabled off' --ex 'directory demo/src' --ex 'list main' --ex 'quit'";
    std::string setCommandGetSource
        = "DBGSOURCER_COMMAND='cat demo/src/%S > %D'";
    std::string command = fmt::format("{} {} {} {}",
                                      setLdPreload,
                                      setMountpoint,
                                      setCommandGetSource,
                                      debuggerCommand);
    std::string output = runCommandAndReturnStdoutAndStderr(command);

    EXPECT_TRUE(doesStringContain(output, "GNU gdb"));
    EXPECT_TRUE(doesStringContain(output, "Reading symbols from demo/build/testprog"));
    EXPECT_FALSE(doesStringContain(output, "not-src/testprog.c: No such file or directory"));
    EXPECT_TRUE(doesStringContain(output, "5\tint main()"));
    EXPECT_TRUE(doesStringContain(output, "7\t    printf(\"The answer is %d.\\n\", get_answer(2, 3, 9));"));
    EXPECT_TRUE(doesStringContain(output, "9\t    return 0;"));
}


// Now check that gdb shows the source code using dbgsourcer.
TEST(gdb, source_moved_main_directory)
{
    std::string debuggerCommand
        = "gdb demo/build/testprog --iex 'set style enabled off' --ex 'directory mnt' --ex 'list main' --ex 'quit'";
    std::string setCommandGetSource
        = "DBGSOURCER_COMMAND='cat demo/src/%S > %D'";
    std::string command = fmt::format("{} {} {} {}",
                                      setLdPreload,
                                      setMountpoint,
                                      setCommandGetSource,
                                      debuggerCommand);
    std::string output = runCommandAndReturnStdoutAndStderr(command);

    EXPECT_TRUE(doesStringContain(output, "GNU gdb"));
    EXPECT_TRUE(doesStringContain(output, "Reading symbols from demo/build/testprog"));
    EXPECT_FALSE(doesStringContain(output, "not-src/testprog.c: No such file or directory"));
    EXPECT_TRUE(doesStringContain(output, "5\tint main()"));
    EXPECT_TRUE(doesStringContain(output, "7\t    printf(\"The answer is %d.\\n\", get_answer(2, 3, 9));"));
    EXPECT_TRUE(doesStringContain(output, "9\t    return 0;"));
}


TEST(gdb, source_moved_lib_directory)
{
    std::string debuggerCommand
        = "gdb demo/build/testprog --iex 'set style enabled off' --ex 'directory mnt/lib' --ex 'list fib' --ex 'list power' --ex 'quit'";
    std::string setCommandGetSource
        = "DBGSOURCER_COMMAND='cat demo/src/%S > %D'";
    std::string command = fmt::format("{} {} {} {}",
                                      setLdPreload,
                                      setMountpoint,
                                      setCommandGetSource,
                                      debuggerCommand);
    std::string output = runCommandAndReturnStdoutAndStderr(command);

    EXPECT_TRUE(doesStringContain(output, "GNU gdb"));
    EXPECT_TRUE(doesStringContain(output, "Reading symbols from demo/build/testprog"));
    EXPECT_FALSE(doesStringContain(output, "not-src/lib/fib.c: No such file or directory"));
    EXPECT_TRUE(doesStringContain(output, "3\tint fib(int f)"));
    EXPECT_TRUE(doesStringContain(output, "5\t    if (f == 0)"));
    EXPECT_TRUE(doesStringContain(output, "7\t        return 0;"));
    EXPECT_TRUE(doesStringContain(output, "1\t#include \"power.h\""));
    EXPECT_TRUE(doesStringContain(output, "3\tint power(int b, int n)"));
    EXPECT_TRUE(doesStringContain(output, "5\t    int result = 1;"));
}


TEST(gdb, source_moved_main_substitute)
{
    std::string debuggerCommand
        = "gdb demo/build/testprog --iex 'set style enabled off' --ex 'set substitute-path not-src ../mnt' --ex 'list main' --ex 'quit'";
    std::string setCommandGetSource
        = "DBGSOURCER_COMMAND='cat demo/src/%S > %D'";
    std::string command = fmt::format("{} {} {} {}",
                                      setLdPreload,
                                      setMountpoint,
                                      setCommandGetSource,
                                      debuggerCommand);
    std::string output = runCommandAndReturnStdoutAndStderr(command);

    EXPECT_TRUE(doesStringContain(output, "GNU gdb"));
    EXPECT_TRUE(doesStringContain(output, "Reading symbols from demo/build/testprog"));
    EXPECT_FALSE(doesStringContain(output, "not-src/testprog.c: No such file or directory"));
    EXPECT_TRUE(doesStringContain(output, "5\tint main()"));
    EXPECT_TRUE(doesStringContain(output, "7\t    printf(\"The answer is %d.\\n\", get_answer(2, 3, 9));"));
    EXPECT_TRUE(doesStringContain(output, "9\t    return 0;"));
}


TEST(gdb, source_moved_lib_substitute)
{
    std::string debuggerCommand
        = "gdb demo/build/testprog --iex 'set style enabled off' --ex 'set substitute-path not-src ../mnt' --ex 'list fib' --ex 'list power.c:1' --ex 'quit'";
    std::string setCommandGetSource
        = "DBGSOURCER_COMMAND='cat demo/src/%S > %D'";
    std::string command = fmt::format("{} {} {} {}",
                                      setLdPreload,
                                      setMountpoint,
                                      setCommandGetSource,
                                      debuggerCommand);
    std::string output = runCommandAndReturnStdoutAndStderr(command);

    EXPECT_TRUE(doesStringContain(output, "GNU gdb"));
    EXPECT_TRUE(doesStringContain(output, "Reading symbols from demo/build/testprog"));
    EXPECT_FALSE(doesStringContain(output, "not-src/testprog.c: No such file or directory"));
    EXPECT_TRUE(doesStringContain(output, "3\tint fib(int f)"));
    EXPECT_TRUE(doesStringContain(output, "5\t    if (f == 0)"));
    EXPECT_TRUE(doesStringContain(output, "7\t        return 0;"));
    EXPECT_TRUE(doesStringContain(output, "1\t#include \"power.h\""));
    EXPECT_TRUE(doesStringContain(output, "3\tint power(int b, int n)"));
    EXPECT_TRUE(doesStringContain(output, "5\t    int result = 1;"));
}


// Check that lldb really cannot find the source code unless we help it.
TEST(lldb, source_moved_main_without_source)
{
    // The `list` command fails so lldb waits for user input instead of
    // executing the `quit` command.
    std::string debuggerCommand
        = "lldb demo/build/testprog -o 'list main' -o 'quit' < /dev/null";
    std::string setCommandGetSource
        = "DBGSOURCER_COMMAND='cat demo/src/%S > %D'";
    std::string command = fmt::format("{} {} {} {}",
                                      setLdPreload,
                                      setMountpoint,
                                      setCommandGetSource,
                                      debuggerCommand);
    std::string output = runCommandAndReturnStdoutAndStderr(command);

    EXPECT_TRUE(doesStringContain(output, "(lldb) target create \"demo/build/testprog\""));
    EXPECT_FALSE(doesStringContain(output, "   5   \tint main()"));
    EXPECT_FALSE(doesStringContain(output, "   7   \t    printf(\"The answer is %d.\\n\", get_answer(2, 3, 9));"));
    EXPECT_FALSE(doesStringContain(output, "   9   \t    return 0;"));
}


// Check that lldb shows the source code if we give it the correct path directly (not using dbgsourcer).
TEST(lldb, source_moved_main_with_real_path)
{
    std::string currentDirectory = std::filesystem::current_path();
    std::string debuggerCommand
        = fmt::format("lldb demo/build/testprog -o 'settings set target.source-map {0}/demo/not-src {0}/demo/src' -o 'list main' -o 'quit'",
                      currentDirectory);
    std::string setCommandGetSource
        = "DBGSOURCER_COMMAND='cat demo/src/%S > %D'";
    std::string command = fmt::format("{} {} {} {}",
                                      setLdPreload,
                                      setMountpoint,
                                      setCommandGetSource,
                                      debuggerCommand);
    std::string output = runCommandAndReturnStdoutAndStderr(command);

    EXPECT_TRUE(doesStringContain(output, "(lldb) target create \"demo/build/testprog\""));
    EXPECT_TRUE(doesStringContain(output, "   5   \tint main()"));
    EXPECT_TRUE(doesStringContain(output, "   7   \t    printf(\"The answer is %d.\\n\", get_answer(2, 3, 9));"));
    EXPECT_TRUE(doesStringContain(output, "   9   \t    return 0;"));
}


// Now check that lldb shows the source code using dbgsourcer.
TEST(lldb, source_moved_main_substitute)
{
    std::string currentDirectory = std::filesystem::current_path();
    std::string debuggerCommand
        = fmt::format("lldb demo/build/testprog -o 'settings set target.source-map {0}/demo/not-src {0}/mnt' -o 'list main' -o 'quit'",
                      currentDirectory);
    std::string setCommandGetSource
        = "DBGSOURCER_COMMAND='cat demo/src/%S > %D'";
    std::string command = fmt::format("{} {} {} {}",
                                      setLdPreload,
                                      setMountpoint,
                                      setCommandGetSource,
                                      debuggerCommand);
    std::string output = runCommandAndReturnStdoutAndStderr(command);

    EXPECT_TRUE(doesStringContain(output, "(lldb) target create \"demo/build/testprog\""));
    EXPECT_FALSE(doesStringContain(output, "not-src/testprog.c: No such file or directory"));
    EXPECT_TRUE(doesStringContain(output, "   5   \tint main()"));
    EXPECT_TRUE(doesStringContain(output, "   7   \t    printf(\"The answer is %d.\\n\", get_answer(2, 3, 9));"));
    EXPECT_TRUE(doesStringContain(output, "   9   \t    return 0;"));
}


TEST(lldb, source_moved_lib_substitute)
{
    std::string currentDirectory = std::filesystem::current_path();
    std::string debuggerCommand
        = fmt::format("lldb demo/build/testprog -o 'settings set target.source-map {0}/demo/not-src {0}/mnt' -o 'list fib' -o 'list power.c:1' -o 'quit'",
                      currentDirectory);
    std::string setCommandGetSource
        = "DBGSOURCER_COMMAND='cat demo/src/%S > %D'";
    std::string command = fmt::format("{} {} {} {}",
                                      setLdPreload,
                                      setMountpoint,
                                      setCommandGetSource,
                                      debuggerCommand);
    std::string output = runCommandAndReturnStdoutAndStderr(command);

    EXPECT_TRUE(doesStringContain(output, "(lldb) target create \"demo/build/testprog\""));
    EXPECT_FALSE(doesStringContain(output, "not-src/testprog.c: No such file or directory"));
    EXPECT_TRUE(doesStringContain(output, "   3   \tint fib(int f)"));
    EXPECT_TRUE(doesStringContain(output, "   5   \t    if (f == 0)"));
    EXPECT_TRUE(doesStringContain(output, "   7   \t        return 0;"));
    EXPECT_TRUE(doesStringContain(output, "   1   \t#include \"power.h\""));
    EXPECT_TRUE(doesStringContain(output, "   3   \tint power(int b, int n)"));
    EXPECT_TRUE(doesStringContain(output, "   5   \t    int result = 1;"));
}


// TODO: Add tests with dlopen() and set DBGSOURCER_NO_INIT.

int main(int argc, char **argv) {
    if (!std::filesystem::exists(libraryPath))
    {
        std::cerr << fmt::format("library not found at path {}!\n",
                                 libraryPath);
        abort();
    }

    tempDirectory = fmt::format("{}/dbgsourcer-test-XXXXXX", tempDirectoryLocation);
    char *mkdresult = mkdtemp(tempDirectory.data());
    if (mkdresult == nullptr)
    {
        std::cerr << fmt::format("mkdtemp failed: {}\n", strerror(errno));
        abort();
    }

    testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}
