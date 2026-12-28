#include "redirect.h"

#undef NDEBUG
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdcountof.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

static void operands(void)
{
    int number;
    assert(sh_dup_operand(SH_LESSAND, "-", &number) == SH_REDIRECT_OK && number == -1);
    assert(sh_dup_operand(SH_GREATAND, "-", &number) == SH_REDIRECT_OK && number == -1);
    assert(sh_fd_number("-", &number) == SH_REDIRECT_INVALID_FD);
    assert(sh_fd_number("0", &number) == SH_REDIRECT_OK && number == 0);
    assert(sh_fd_number("0009", &number) == SH_REDIRECT_OK && number == 9);
    const char *invalid[] = {
        "", " ", " 1", "1 ", "1\n", "+2", "-0", "-1", "--", "2-", "0x1",
        "1a", "log", "99999999999999999999999999999999999999999999"
    };
    for (size_t i = 0; i < countof(invalid); ++i) {
        assert(sh_dup_operand(SH_LESSAND, invalid[i], &number) == SH_REDIRECT_INVALID_FD);
        assert(sh_dup_operand(SH_GREATAND, invalid[i], &number) == SH_REDIRECT_INVALID_FD);
    }

    long limit = sysconf(_SC_OPEN_MAX);
    if (limit > 0 && limit <= INT_MAX) {
        char text[LONG_WIDTH + 1];
        snprintf(text, sizeof text, "%ld", limit - 1);
        assert(sh_fd_number(text, &number) == SH_REDIRECT_OK && number == limit - 1);
        snprintf(text, sizeof text, "%ld", limit);
        assert(sh_fd_number(text, &number) == SH_REDIRECT_INVALID_FD);
    }
}

static int location_fd(const struct sh_location_variable *variable)
{
    int fd;
    assert(variable->value && sh_fd_number(variable->value, &fd) == SH_REDIRECT_OK);
    int flags = fcntl(fd, F_GETFD);
    assert(fd >= 10 && flags >= 0 && (flags & FD_CLOEXEC));
    return fd;
}

static void check_closed(int fd)
{
    assert(fcntl(fd, F_GETFD) == -1 && errno == EBADF);
}

static void access_modes(void)
{
    const int modes[] = {O_RDONLY, O_WRONLY, O_RDWR};
    const enum sh_token_kind ops[] = {SH_LESSAND, SH_GREATAND};
    struct sh_location_variable var = {.value = strdup("original")};
    assert(var.value);
    for (size_t i = 0; i < countof(modes); ++i) {
        int source = open("/dev/null", modes[i] | O_CLOEXEC | O_NONBLOCK);
        assert(source >= 0);
        char text[INT_WIDTH + 1];
        snprintf(text, sizeof text, "%d", source);
        for (size_t j = 0; j < countof(ops); ++j) {
            bool wrong = (ops[j] == SH_LESSAND && modes[i] == O_WRONLY) ||
                         (ops[j] == SH_GREATAND && modes[i] == O_RDONLY);
            struct sh_location_save save;
            int fd = -1;
            if (wrong) {
                assert(sh_dup_operand(ops[j], text, &fd) == SH_REDIRECT_WRONG_MODE);
                assert(sh_location_dup(&var, ops[j], text, &save) == SH_REDIRECT_WRONG_MODE);
                assert(sh_location_dup(&var, ops[j], text, nullptr) == SH_REDIRECT_WRONG_MODE);
            } else {
                assert(sh_dup_operand(ops[j], text, &fd) == SH_REDIRECT_OK && fd == source);
                assert(sh_location_dup(&var, ops[j], text, &save) == SH_REDIRECT_OK);
                assert((fcntl(location_fd(&var), F_GETFL) & O_ACCMODE) == modes[i]);
                assert(sh_location_restore(&save) == SH_REDIRECT_OK);
            }
            assert(strcmp(var.value, "original") == 0);
        }
        assert(close(source) == 0);
    }
    free(var.value);
}

static void allocation(void)
{
    /* If open() itself finds a number above 9, it is already the
       correct one. Duplicating it would skip the lowest free slot. */
    int low[10];
    size_t count = 0;
    int available;
    for (;;) {
        available = open("/dev/null", O_RDONLY);
        assert(available >= 0);
        if (available >= 10)
            break;
        low[count++] = available;
    }
    assert(close(available) == 0);
    struct sh_location_variable var = {.value = strdup("1")};
    assert(var.value);
    struct sh_location_save save;
    assert(sh_location_open(&var, "/dev/null", O_RDONLY, &save) == SH_REDIRECT_OK);
    assert(location_fd(&var) == available);
    assert(sh_location_restore(&save) == SH_REDIRECT_OK);
    check_closed(available);
    assert(strcmp(var.value, "1") == 0);
    free(var.value);
    while (count)
        assert(close(low[--count]) == 0);
}

static void temporary(void)
{
    struct sh_location_variable var = {};
    struct sh_location_save outer, inner;
    int source = open("/dev/null", O_RDWR);
    assert(source >= 0);
    int available = fcntl(source, F_DUPFD, 10);
    assert(available >= 10 && close(available) == 0);
    assert(sh_location_open(&var, "/dev/null", O_RDONLY, &outer) == SH_REDIRECT_OK);
    assert(location_fd(&var) == available);
    char text[INT_WIDTH + 1];
    snprintf(text, sizeof text, "%d", source);
    assert(sh_location_dup(&var, SH_LESSAND, text, &inner) == SH_REDIRECT_OK);
    int other = location_fd(&var);
    assert(other > available && fcntl(available, F_GETFD) >= 0);

    /* A change to the temporary value must not change which fd is released. */
    free(var.value);
    var.value = strdup("changed");
    assert(var.value);
    assert(sh_location_restore(&inner) == SH_REDIRECT_OK);
    check_closed(other);
    assert(location_fd(&var) == available);
    assert(sh_location_restore(&outer) == SH_REDIRECT_OK);
    check_closed(available);
    assert(!var.value && close(source) == 0);
}

static void temporary_closure(void)
{
    struct sh_location_variable var = {};
    struct sh_location_save closed, inner;
    assert(sh_location_close(&var, &closed) == SH_REDIRECT_UNSET_LOCATION);
    var.value = strdup("bad");
    assert(var.value && sh_location_close(&var, &closed) == SH_REDIRECT_INVALID_FD);
    assert(strcmp(var.value, "bad") == 0);

    int pipefd[2];
    assert(pipe(pipefd) == 0);
    char text[INT_WIDTH + 1];
    snprintf(text, sizeof text, "%d", pipefd[0]);
    assert(sh_location_dup(&var, SH_LESSAND, text, nullptr) == SH_REDIRECT_OK);
    int fd = location_fd(&var);
    assert(close(pipefd[0]) == 0);
    assert(write(pipefd[1], "x", 1) == 1);
    var.readonly = true;
    assert(sh_location_close(&var, &closed) == SH_REDIRECT_READONLY_LOCATION);
    assert(location_fd(&var) == fd);
    var.readonly = false;

    /* Closing is independent of the access mode. The same number and
       variable are both available to a nested redirection. */
    assert(sh_location_dup(&var, SH_GREATAND, "-", &closed) == SH_REDIRECT_OK);
    assert(!var.value);
    check_closed(fd);
    assert(fcntl(closed.backup, F_GETFD) & FD_CLOEXEC);
    assert(sh_location_open(&var, "/dev/null", O_WRONLY, &inner) == SH_REDIRECT_OK);
    assert(location_fd(&var) == fd);
    assert(sh_location_restore(&inner) == SH_REDIRECT_OK && !var.value);
    check_closed(fd);
    assert(sh_location_restore(&closed) == SH_REDIRECT_OK);
    check_closed(closed.backup);
    assert(location_fd(&var) == fd);
    char byte;
    assert(read(fd, &byte, 1) == 1 && byte == 'x');
    assert(sh_location_close(&var, nullptr) == SH_REDIRECT_OK);

    /* A plain descriptor retains its original flags and the variable
       retains its spelling, even if changed during the command. */
    snprintf(text, sizeof text, "00%d", pipefd[1]);
    var.value = strdup(text);
    assert(var.value && fcntl(pipefd[1], F_GETFD) == 0);
    assert(sh_location_dup(&var, SH_LESSAND, "-", &closed) == SH_REDIRECT_OK);
    assert(!var.value);
    check_closed(pipefd[1]);
    var.value = strdup("changed");
    assert(var.value && sh_location_restore(&closed) == SH_REDIRECT_OK);
    assert(strcmp(var.value, text) == 0 && fcntl(pipefd[1], F_GETFD) == 0);
    check_closed(closed.backup);
    assert(close(pipefd[1]) == 0);

    /* An already closed descriptor stays closed across the scope. */
    assert(sh_location_close(&var, &closed) == SH_REDIRECT_OK && !var.value);
    assert(sh_location_restore(&closed) == SH_REDIRECT_OK);
    assert(strcmp(var.value, text) == 0);
    check_closed(pipefd[1]);
    free(var.value);
}

static void persistent(void)
{
    char name[] = "/tmp/sh-redirect-XXXXXX";
    int file = mkstemp(name);
    assert(file >= 0 && write(file, "data", 4) == 4);
    struct sh_location_variable var = {.value = strdup("old"), .readonly = true};
    assert(var.value);
    assert(sh_location_open(&var, name, O_WRONLY | O_TRUNC, nullptr)
           == SH_REDIRECT_READONLY_LOCATION);
    assert(lseek(file, 0, SEEK_END) == 4);
    assert(sh_location_dup(&var, SH_GREATAND, "1", nullptr) == SH_REDIRECT_READONLY_LOCATION);
    assert(strcmp(var.value, "old") == 0);
    var.readonly = false;
    assert(sh_location_open(&var, name, O_RDONLY, nullptr) == SH_REDIRECT_OK);
    assert(unlink(name) == 0 && close(file) == 0);
    int fd = location_fd(&var);
    char buf[4];
    assert(read(fd, buf, sizeof buf) == 4 && memcmp(buf, "data", 4) == 0);
    var.readonly = true;
    assert(sh_location_close(&var, nullptr) == SH_REDIRECT_READONLY_LOCATION);
    assert(location_fd(&var) == fd);
    var.readonly = false;
    assert(sh_location_dup(&var, SH_LESSAND, "-", nullptr) == SH_REDIRECT_OK && !var.value);
    check_closed(fd);
    assert(sh_location_close(&var, nullptr) == SH_REDIRECT_UNSET_LOCATION);

    assert(sh_location_open(&var, "/dev/null", O_RDONLY, nullptr) == SH_REDIRECT_OK);
    int source;
    assert(sh_dup_operand(SH_LESSAND, var.value, &source) == SH_REDIRECT_OK);
    assert(source == location_fd(&var) && close(source) == 0);
    assert(sh_dup_operand(SH_LESSAND, var.value, &source) == SH_REDIRECT_INVALID_FD);
    assert(sh_location_close(&var, nullptr) == SH_REDIRECT_OK && !var.value);
    var.value = strdup("-");
    assert(var.value && sh_location_close(&var, nullptr) == SH_REDIRECT_INVALID_FD);
    assert(sh_location_open(&var, "", O_RDONLY, nullptr) == SH_REDIRECT_SYSTEM);
    assert(strcmp(var.value, "-") == 0);
    free(var.value);
}

static void inheritance(const char *program)
{
    int pipefd[2];
    assert(pipe(pipefd) == 0);
    struct sh_location_variable var = {};
    char text[INT_WIDTH + 1];
    snprintf(text, sizeof text, "%d", pipefd[1]);
    assert(sh_location_dup(&var, SH_GREATAND, text, nullptr) == SH_REDIRECT_OK);
    int fd = location_fd(&var);
    assert(close(pipefd[1]) == 0);
    pid_t pid = fork();
    assert(pid >= 0);
    if (pid == 0) {
        /* Explicitly redirect stdout. The named fd itself must not leak. */
        assert(dup2(fd, STDOUT_FILENO) == STDOUT_FILENO);
        execl(program, program, "--check-closed", var.value, (char *)nullptr);
        _Exit(127);
    }
    int status;
    assert(waitpid(pid, &status, 0) == pid);
    assert(WIFEXITED(status) && WEXITSTATUS(status) == 0);
    assert(location_fd(&var) == fd);
    assert(sh_location_dup(&var, SH_GREATAND, "-", nullptr) == SH_REDIRECT_OK);
    char byte;
    assert(read(pipefd[0], &byte, 1) == 1 && byte == 'x');
    assert(close(pipefd[0]) == 0);
}

int main(int argc, char **argv)
{
    if (argc == 3 && strcmp(argv[1], "--check-closed") == 0) {
        int fd;
        assert(sh_fd_number(argv[2], &fd) == SH_REDIRECT_OK);
        check_closed(fd);
        assert(write(STDOUT_FILENO, "x", 1) == 1);
        return 0;
    }
    operands();
    access_modes();
    allocation();
    temporary();
    temporary_closure();
    persistent();
    inheritance(argv[0]);
}
