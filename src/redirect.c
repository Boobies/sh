#include "redirect.h"

#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdckdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

enum sh_redirect_error sh_fd_number(const char *text, int *fd)
{
    if (!*text)
        return SH_REDIRECT_INVALID_FD;
    int number = 0;
    for (; *text; ++text) {
        if (*text < '0' || *text > '9' || ckd_mul(&number, number, 10) ||
            ckd_add(&number, number, *text - '0'))
            return SH_REDIRECT_INVALID_FD;
    }

    /* OPEN_MAX can change during the shell's lifetime. */
    errno = 0;
    long limit = sysconf(_SC_OPEN_MAX);
    if (limit == -1 && errno)
        return SH_REDIRECT_SYSTEM;
    if (limit != -1 && number >= limit)
        return SH_REDIRECT_INVALID_FD;
    *fd = number;
    return SH_REDIRECT_OK;
}

enum sh_redirect_error sh_dup_operand(enum sh_token_kind op, const char *text, int *fd)
{
    assert(op == SH_LESSAND || op == SH_GREATAND);
    if (strcmp(text, "-") == 0) {
        *fd = -1;
        return SH_REDIRECT_OK;
    }
    int number;
    enum sh_redirect_error result = sh_fd_number(text, &number);
    if (result != SH_REDIRECT_OK)
        return result;
    int flags = fcntl(number, F_GETFL);
    if (flags == -1)
        return errno == EBADF ? SH_REDIRECT_INVALID_FD : SH_REDIRECT_SYSTEM;
    int mode = flags & O_ACCMODE;
    if (mode != O_RDWR && mode != (op == SH_LESSAND ? O_RDONLY : O_WRONLY))
        return SH_REDIRECT_WRONG_MODE;
    *fd = number;
    return SH_REDIRECT_OK;
}

static enum sh_redirect_error close_fd(int fd)
{
#ifdef POSIX_CLOSE_RESTART
    int result = posix_close(fd, 0);
#else
    /* On older systems EINTR can leave the number free for reuse. */
    int result = close(fd);
#endif
    return result == 0 || errno == EBADF ? SH_REDIRECT_OK : SH_REDIRECT_SYSTEM;
}

static enum sh_redirect_error discard_fd(int fd)
{
    int error = errno;
    close_fd(fd);
    errno = error;
    return SH_REDIRECT_SYSTEM;
}

/* Take ownership of a newly allocated descriptor. Save the original
   binding separately so cleanup never uses a number edited by the command. */
static enum sh_redirect_error bind_location(struct sh_location_variable *variable,
                                            int fd, struct sh_location_save *save)
{
    if (fd < 0)
        return SH_REDIRECT_SYSTEM;
    char number[INT_WIDTH + 1];
    snprintf(number, sizeof number, "%d", fd);
    char *value = strdup(number);
    if (!value)
        return discard_fd(fd);
    if (save)
        *save = (struct sh_location_save){variable, variable->value, fd, .backup = -1};
    else
        free(variable->value);
    variable->value = value;
    return SH_REDIRECT_OK;
}

enum sh_redirect_error sh_location_open(struct sh_location_variable *variable,
                                        const char *path, int flags,
                                        struct sh_location_save *save)
{
    if (variable->readonly)
        return SH_REDIRECT_READONLY_LOCATION;
    int fd = open(path, flags | O_CLOEXEC, 0666);
    if (fd < 0)
        return SH_REDIRECT_SYSTEM;
    /* open() already chose the lowest free number. Move it only if
       it lies below the range for automatic allocation. */
    if (fd < 10) {
        int moved = fcntl(fd, F_DUPFD_CLOEXEC, 10);
        if (moved < 0)
            return discard_fd(fd);
        if (close_fd(fd) != SH_REDIRECT_OK)
            return discard_fd(moved);
        fd = moved;
    }
    return bind_location(variable, fd, save);
}

enum sh_redirect_error sh_location_dup(struct sh_location_variable *variable,
                                       enum sh_token_kind op, const char *operand,
                                       struct sh_location_save *save)
{
    if (variable->readonly)
        return SH_REDIRECT_READONLY_LOCATION;
    int source;
    enum sh_redirect_error result = sh_dup_operand(op, operand, &source);
    if (result != SH_REDIRECT_OK)
        return result;
    if (source == -1)
        return sh_location_close(variable, save);
    return bind_location(variable, fcntl(source, F_DUPFD_CLOEXEC, 10), save);
}

enum sh_redirect_error sh_location_close(struct sh_location_variable *variable,
                                         struct sh_location_save *save)
{
    if (variable->readonly)
        return SH_REDIRECT_READONLY_LOCATION;
    if (!variable->value)
        return SH_REDIRECT_UNSET_LOCATION;
    int fd;
    enum sh_redirect_error result = sh_fd_number(variable->value, &fd);
    if (result != SH_REDIRECT_OK)
        return result;

    /* Preserve the open file description before making the number
       available for reuse. An already closed descriptor needs no copy. */
    int backup = -1, flags = 0;
    if (save) {
        flags = fcntl(fd, F_GETFD);
        if (flags == -1) {
            if (errno != EBADF)
                return SH_REDIRECT_SYSTEM;
        } else {
            backup = fcntl(fd, F_DUPFD_CLOEXEC, 10);
            if (backup == -1)
                return SH_REDIRECT_SYSTEM;
        }
    }
    if ((!save || backup != -1) && close_fd(fd) != SH_REDIRECT_OK)
        return backup == -1 ? SH_REDIRECT_SYSTEM : discard_fd(backup);
    if (save)
        *save = (struct sh_location_save){variable, variable->value, fd, backup, flags};
    else
        free(variable->value);
    variable->value = nullptr;
    return SH_REDIRECT_OK;
}

enum sh_redirect_error sh_location_restore(struct sh_location_save *save)
{
    free(save->variable->value);
    save->variable->value = save->previous;
    if (save->backup == -1)
        return close_fd(save->fd);

    /* dup2 restores the original number and clears descriptor flags. */
    int restored;
    do {
        restored = dup2(save->backup, save->fd);
    } while (restored == -1 && errno == EINTR);
    if (restored == -1)
        return discard_fd(save->backup);
    if (save->flags && fcntl(restored, F_SETFD, save->flags) == -1) {
        /* Never leave a private descriptor inheritable on failure. */
        discard_fd(restored);
        return discard_fd(save->backup);
    }
    save->fd = restored;
    return close_fd(save->backup);
}
