#include "input.h"

#undef NDEBUG
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <stdcountof.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static void check_lines(struct sh_input *input)
{
    const char *expected[] = {"first\n", "\n", "last"};
    struct sh_line line;
    for (size_t i = 0; i < countof(expected); ++i) {
        assert(sh_read_line(input, &line) == SH_LINE);
        assert(input->number == i + 1);
        assert(line.length == strlen(expected[i]));
        assert(memcmp(line.data, expected[i], line.length) == 0);
    }
    assert(sh_read_line(input, &line) == SH_END);
    assert(input->number == 3);
    sh_input_destroy(input);
}

static void check_sources(void)
{
    const char *script = "first\n\nlast";
    check_lines(&(struct sh_input){.string = script});
    FILE *stream = tmpfile();
    assert(stream);
    assert(fputs(script, stream) >= 0);
    rewind(stream);
    check_lines(&(struct sh_input){.stream = stream});
    assert(fclose(stream) == 0);

    struct sh_line line;
    struct sh_input empty = {.string = ""};
    assert(sh_read_line(&empty, &line) == SH_END);
    assert(empty.number == 0);
    sh_input_destroy(&empty);
}

static void check_long_line(void)
{
    FILE *stream = tmpfile();
    assert(stream);
    const size_t size = 1024 * 1024;
    char *data = malloc(size);
    assert(data);
    memset(data, 'a', size);
    assert(fwrite(data, 1, size, stream) == size);
    rewind(stream);
    struct sh_input input = {.stream = stream};
    struct sh_line line;
    assert(sh_read_line(&input, &line) == SH_LINE);
    assert(line.length == size && memcmp(line.data, data, size) == 0);
    assert(sh_read_line(&input, &line) == SH_END);
    sh_input_destroy(&input);
    assert(fclose(stream) == 0);
    free(data);
}

static void check_shared_stdin(void)
{
    int fds[2];
    assert(pipe(fds) == 0);
    int flags = fcntl(fds[0], F_GETFL);
    assert(flags != -1);
    assert(fcntl(fds[0], F_SETFL, flags | O_NONBLOCK) == 0);
    FILE *stream = fdopen(fds[0], "r");
    assert(stream && sh_prepare_stdin(stream) == 0);
    assert(fcntl(fds[0], F_GETFL) == flags);

    const char script[] = "cmd\n\0\xff\x01\x02\nnext\n";
    assert(write(fds[1], script, sizeof script - 1) == sizeof script - 1);
    assert(close(fds[1]) == 0);

    struct sh_input input = {.stream = stream};
    struct sh_line line;
    assert(sh_read_line(&input, &line) == SH_LINE);
    assert(line.length == 4 && memcmp(line.data, "cmd\n", 4) == 0);
    char value[5];
    assert(read(fds[0], value, sizeof value) == sizeof value);
    assert(memcmp(value, script + 4, sizeof value) == 0);
    assert(sh_read_line(&input, &line) == SH_LINE);
    assert(line.length == 5 && memcmp(line.data, "next\n", 5) == 0);
    assert(sh_read_line(&input, &line) == SH_END);
    sh_input_destroy(&input);
    assert(fclose(stream) == 0);
}

static void check_read_error(void)
{
    /* A nonblocking stream with a writer and no data gives a read error
       without requiring a filesystem-specific failure. */
    int fds[2];
    assert(pipe(fds) == 0);
    int flags = fcntl(fds[0], F_GETFL);
    assert(flags != -1);
    assert(fcntl(fds[0], F_SETFL, flags | O_NONBLOCK) == 0);
    FILE *stream = fdopen(fds[0], "r");
    assert(stream);
    struct sh_input input = {.stream = stream};
    struct sh_line line;
    assert(sh_read_line(&input, &line) == SH_READ_ERROR);
    assert(errno == EAGAIN);
    assert(input.number == 0);
    sh_input_destroy(&input);
    assert(close(fds[1]) == 0);
    assert(fclose(stream) == 0);
}

int main(void)
{
    check_sources();
    check_long_line();
    check_shared_stdin();
    check_read_error();
}
