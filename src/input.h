#ifndef SH_INPUT_H
#define SH_INPUT_H

#include <stddef.h>
#include <stdio.h>

/* Initialize exactly one of string and stream. All streams are borrowed. */
struct sh_input {
    const char *string;
    FILE *stream;
    FILE *verbose;  /* Optional copy of the input as read (set -v). */
    size_t number;
    char *buffer;
    size_t capacity;
};

struct sh_line {
    const char *data;
    size_t length;
};

enum sh_read_result {
    SH_LINE,
    SH_END,
    SH_READ_ERROR,
    SH_WRITE_ERROR,
    SH_NUL_BYTE
};

/* Call before any other operation on a stream used as shell standard input. */
int sh_prepare_stdin(FILE *stream);

/* A line includes its newline, if present, and is valid until the next read. */
enum sh_read_result sh_read_line(struct sh_input *input, struct sh_line *line);
void sh_input_destroy(struct sh_input *input);

#endif
