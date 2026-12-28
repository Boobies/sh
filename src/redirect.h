#ifndef SH_REDIRECT_H
#define SH_REDIRECT_H

#include "lexer.h"

enum sh_redirect_error {
    SH_REDIRECT_OK,
    SH_REDIRECT_MISSING_DELIMITER,
    SH_REDIRECT_INVALID_FD,
    SH_REDIRECT_WRONG_MODE,
    SH_REDIRECT_UNSET_LOCATION,
    SH_REDIRECT_READONLY_LOCATION,
    SH_REDIRECT_SYSTEM  /* errno describes the failed operation. */
};

/* XCU 2.7. Parse a descriptor in the current system range. */
enum sh_redirect_error sh_fd_number(const char *text, int *fd);

/* XCU 2.7.5 and 2.7.6. For SH_LESSAND require a readable descriptor,
   for SH_GREATAND a writable one. A single '-' returns -1 in fd. */
enum sh_redirect_error sh_dup_operand(enum sh_token_kind op, const char *text, int *fd);

/* The caller resolves the location name to a stable variable slot.
   The slot owns its value, which is null when the variable is unset. */
struct sh_location_variable {
    char *value;
    bool readonly;
};

struct sh_location_save {
    struct sh_location_variable *variable;
    char *previous;
    int fd;
    int backup;  /* Saved open file description, or -1 if originally closed. */
    int flags;   /* Original descriptor flags when backup is present. */
};

/* Supply one save per temporary redirection and restore successful
   redirections in reverse order. A null save makes the binding persistent
   for exec without a utility. Supply file opening flags or the expanded
   operand of <& or >&. Both operators accept '-' to close a location. */
enum sh_redirect_error sh_location_open(struct sh_location_variable *variable,
                                        const char *path, int flags,
                                        struct sh_location_save *save);
enum sh_redirect_error sh_location_dup(struct sh_location_variable *variable,
                                       enum sh_token_kind op, const char *operand,
                                       struct sh_location_save *save);
enum sh_redirect_error sh_location_close(struct sh_location_variable *variable,
                                         struct sh_location_save *save);
enum sh_redirect_error sh_location_restore(struct sh_location_save *save);

#endif
