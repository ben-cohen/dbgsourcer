# vim: noet

BUILDDIR=build
SRCDIR=src

CFLAGS += -ggdb -Wall -Werror -Wfatal-errors -Iinclude

# Pretend the source code is somewhere else
CFLAGS += -fdebug-prefix-map=src=not-src

INPUTS=$(wildcard $(SRCDIR)/*.c) $(wildcard $(SRCDIR)/lib/*.c)
OBJECTS=$(patsubst $(SRCDIR)/%.c,$(BUILDDIR)/%.o,$(INPUTS))
EXECUTABLE=$(BUILDDIR)/testprog

all: $(EXECUTABLE)

$(BUILDDIR)/%.o: $(SRCDIR)/%.c
	mkdir -p $(BUILDDIR) $(BUILDDIR)/lib
	$(CC) -c -o $@ $< $(CFLAGS) -ggdb

$(EXECUTABLE): $(INPUTS) $(OBJECTS)
	$(CC) -o $@ $(OBJECTS)

.PHONY: all

clean:
	$(RM) $(EXECUTABLE) $(OBJECTS)
