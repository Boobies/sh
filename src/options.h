#ifndef SH_OPTIONS_H
#define SH_OPTIONS_H

/* Options shared with the set special built-in (XCU 2.15). */
enum sh_option {
    SH_ALLEXPORT, SH_NOTIFY, SH_NOCLOBBER, SH_ERREXIT, SH_NOGLOB, SH_HASH,
    SH_MONITOR, SH_NOEXEC, SH_NOUNSET, SH_VERBOSE, SH_XTRACE,
    SH_IGNOREEOF, SH_NOLOG, SH_PIPEFAIL, SH_VI, SH_OPTION_COUNT
};

/* Pointers borrow argv. With neither a file nor a string, read stdin. */
struct sh_invocation {
    bool options[SH_OPTION_COUNT];
    bool interactive;  /* Explicit -i, before automatic terminal detection. */
    const char *file;
    const char *string;
    const char *name;  /* $0 */
    int count;
    char **arguments;  /* $1 onwards */
};

enum sh_usage {
    SH_USAGE_OK,
    SH_UNKNOWN_OPTION,
    SH_UNKNOWN_NAME,
    SH_MISSING_NAME,
    SH_MISSING_STRING,
    SH_CONFLICTING_SOURCES
};

/* On an option error, *argument identifies the offending argument. */
enum sh_usage sh_parse_arguments(int argc, char **argv, struct sh_invocation *invocation,
                                 const char **argument);

#endif
