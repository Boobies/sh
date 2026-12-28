#include "input.h"

#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

int sh_prepare_stdin(FILE *stream)
{
    /* A command may read from the same open file description as the shell. */
    if (setvbuf(stream, nullptr, _IONBF, 0) != 0)
        return -1;

    int fd = fileno(stream);
    if (fd < 0)
        return -1;
    int flags = fcntl(fd, F_GETFL);
    if (flags < 0)
        return -1;
    if (!(flags & O_NONBLOCK))
        return 0;

    struct stat status;
    if (fstat(fd, &status) < 0)
        return -1;
    if (S_ISFIFO(status.st_mode) || isatty(fd))
        return fcntl(fd, F_SETFL, flags & ~O_NONBLOCK);
    return 0;
}

enum sh_read_result sh_read_line(struct sh_input *input, struct sh_line *line)
{
    if (input->string) {
        const char *start = input->string;
        if (!*start)
            return SH_END;
        const char *end = strchr(start, '\n');
        line->data = start;
        line->length = end ? (size_t)(end - start) + 1 : strlen(start);
        input->string += line->length;
    } else {
        ssize_t n = getline(&input->buffer, &input->capacity, input->stream);
        if (n < 0)
            return feof(input->stream) && !ferror(input->stream)
                ? SH_END : SH_READ_ERROR;
        if (ferror(input->stream))
            return SH_READ_ERROR;
        line->data = input->buffer;
        line->length = (size_t)n;
    }

    ++input->number;
    if (input->verbose &&
        fwrite(line->data, 1, line->length, input->verbose) != line->length)
        return SH_WRITE_ERROR;
    if (memchr(line->data, '\0', line->length))
        return SH_NUL_BYTE;
    return SH_LINE;
}

void sh_input_destroy(struct sh_input *input)
{
    free(input->buffer);
    *input = (struct sh_input){};
}
