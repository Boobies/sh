#ifndef SH_SPLIT_H
#define SH_SPLIT_H

#include <stddef.h>

struct sh_span {
    size_t offset, length;
};

struct sh_ifs {
    struct sh_delimiter *characters;
    size_t count;
};

enum sh_ifs_result { SH_IFS_OK, SH_IFS_NOMEM, SH_IFS_ENCODING };

/* Decode a set IFS for one use in the current LC_CTYPE. Store only the
   original string on assignment. The table borrows it until sh_ifs_destroy. */
enum sh_ifs_result sh_ifs_init(struct sh_ifs *ifs, const char *value);
void sh_ifs_destroy(struct sh_ifs *ifs);

/* XCU 2.6.5 operates on one input field at a time, before quote removal.
   Each unquoted expansion supplies a distinct, possibly empty span.
   Spans must be disjoint, in input order and within the field. The
   iterator borrows the input and raw IFS. */
struct sh_splitter {
    const char *text;
    size_t length;
    const struct sh_span *expansions;
    size_t count;
    const char *ifs;  /* Null for unset, "" for empty. */

    struct sh_ifs delimiters;
    size_t offset, index;
    bool done;
};

/* Call at field splitting time. A field without unquoted expansions
   never uses IFS. On success, release the table with sh_split_destroy. */
enum sh_ifs_result sh_split_init(struct sh_splitter *s);
void sh_split_destroy(struct sh_splitter *s);

/* Return a span of the original field, keeping its quoting metadata usable. */
bool sh_split_next(struct sh_splitter *s, struct sh_span *result);

#endif
