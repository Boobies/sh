.POSIX:

CC = cc
CSTD = -std=c2y
CFLAGS = -O2 -g -Wall -Wextra -Wpedantic
SH_CPPFLAGS = -D_XOPEN_SOURCE=800 -Isrc

tests = tests/test_input tests/test_lexer tests/test_parser tests/test_split
parser_objects = src/input.o src/lexer.o src/parser.o
objects = $(parser_objects) src/split.o
test_objects = tests/test_input.o tests/test_lexer.o tests/test_parser.o tests/test_split.o

all: $(tests)

check: all
	./tests/test_input
	./tests/test_lexer
	./tests/test_parser
	./tests/test_split

.c.o:
	$(CC) $(CSTD) $(SH_CPPFLAGS) $(CPPFLAGS) $(CFLAGS) -c -o $@ $<

$(parser_objects) tests/test_input.o tests/test_lexer.o tests/test_parser.o: src/input.h
src/split.o tests/test_split.o: src/split.h
src/lexer.o src/parser.o tests/test_lexer.o tests/test_parser.o: src/lexer.h
src/parser.o tests/test_parser.o: src/parser.h

tests/test_input: tests/test_input.o src/input.o
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ tests/test_input.o src/input.o $(LDLIBS)

tests/test_lexer: tests/test_lexer.o src/lexer.o src/input.o
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ tests/test_lexer.o src/lexer.o src/input.o $(LDLIBS)

tests/test_parser: tests/test_parser.o $(parser_objects)
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ tests/test_parser.o $(parser_objects) $(LDLIBS)

tests/test_split: tests/test_split.o src/split.o
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ tests/test_split.o src/split.o $(LDLIBS)

clean:
	rm -f $(objects) $(test_objects) $(tests)

.PHONY: all check clean
