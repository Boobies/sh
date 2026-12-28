.POSIX:

CC = cc
CSTD = -std=c2y
CFLAGS = -O2 -g -Wall -Wextra -Wpedantic
SH_CPPFLAGS = -D_XOPEN_SOURCE=800 -Isrc

tests = tests/test_input tests/test_lexer tests/test_parser tests/test_split tests/test_redirect tests/test_options
parser_objects = src/input.o src/lexer.o src/parser.o
sh_objects = src/sh.o src/options.o $(parser_objects)
objects = $(sh_objects) src/split.o src/redirect.o
test_objects = $(tests:%=%.o)

all: sh $(tests)

check: all
	./tests/test_input
	./tests/test_lexer
	./tests/test_parser
	./tests/test_split
	./tests/test_redirect
	./tests/test_options
	$(SHELL) tests/test_sh.sh ./sh

.c.o:
	$(CC) $(CSTD) $(SH_CPPFLAGS) $(CPPFLAGS) $(CFLAGS) -c -o $@ $<

src/sh.o src/options.o tests/test_options.o: src/options.h
src/sh.o $(parser_objects) tests/test_input.o tests/test_lexer.o tests/test_parser.o: src/input.h
src/lexer.o src/split.o: src/characters.h
src/split.o tests/test_split.o: src/split.h
src/sh.o src/lexer.o src/parser.o tests/test_lexer.o tests/test_parser.o: src/lexer.h
src/sh.o src/parser.o tests/test_parser.o: src/parser.h src/redirect.h
src/redirect.o tests/test_redirect.o: src/redirect.h src/lexer.h src/input.h

sh: $(sh_objects)
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ $(sh_objects) $(LDLIBS)

tests/test_input: tests/test_input.o src/input.o
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ tests/test_input.o src/input.o $(LDLIBS)

tests/test_lexer: tests/test_lexer.o src/lexer.o src/input.o
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ tests/test_lexer.o src/lexer.o src/input.o $(LDLIBS)

tests/test_parser: tests/test_parser.o $(parser_objects)
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ tests/test_parser.o $(parser_objects) $(LDLIBS)

tests/test_split: tests/test_split.o src/split.o
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ tests/test_split.o src/split.o $(LDLIBS)

tests/test_redirect: tests/test_redirect.o src/redirect.o
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ tests/test_redirect.o src/redirect.o $(LDLIBS)

tests/test_options: tests/test_options.o src/options.o
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ tests/test_options.o src/options.o $(LDLIBS)

clean:
	rm -f sh $(objects) $(test_objects) $(tests)

.PHONY: all check clean
