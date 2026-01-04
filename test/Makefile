# vim: noet

GOOGLETEST_DIR=/usr/src/googletest/googletest

CFLAGS += -ggdb -Wall -Werror -Wfatal-errors -O0
CXXFLAGS += $(CFLAGS) -I/usr/src/gtest/include

all: test demo

test: test.o
	$(CXX) -o test test.o $(CXXFLAGS) -lgtest -lgtest_main -lpthread -lfmt

test.o: test.cpp
	$(CXX) -c test.cpp $(CXXFLAGS)

.PHONY: all demo

demo:
	$(MAKE) -C demo

run_test: test
	./test

clean:
	$(RM) test test.o
	$(MAKE) -C demo clean

