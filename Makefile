# vim: noet
#
# Makefile for dbgsourcer

CFLAGS += -ggdb -Wall -Werror -Wfatal-errors

all: dbgsourcer.so

dbgsourcer.so: dbgsourcer.o
	$(CC) -shared -o dbgsourcer.so dbgsourcer.o -ldl $(CFLAGS)

dbgsourcer.o: dbgsourcer.c
	$(CC) -fPIC -c dbgsourcer.c $(CFLAGS)

.PHONY: all test

test:
	$(MAKE) -C test

run_test:
	$(MAKE) -C test run_test

clean:
	$(RM) dbgsourcer.so dbgsourcer.o
	$(MAKE) -C test clean
