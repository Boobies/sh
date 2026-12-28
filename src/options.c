#include "options.h"

#include <string.h>

/* Each spelling selects the same setting as its counterpart. In particular
   the obsolescent -h option has no corresponding -o name. */
static const struct {
    char letter;
    const char *name;
} spelling[SH_OPTION_COUNT] = {
    [SH_ALLEXPORT] = {'a', "allexport"},
    [SH_NOTIFY]    = {'b', "notify"},
    [SH_NOCLOBBER] = {'C', "noclobber"},
    [SH_ERREXIT]   = {'e', "errexit"},
    [SH_NOGLOB]    = {'f', "noglob"},
    [SH_HASH]      = {'h', nullptr},
    [SH_MONITOR]   = {'m', "monitor"},
    [SH_NOEXEC]    = {'n', "noexec"},
    [SH_NOUNSET]   = {'u', "nounset"},
    [SH_VERBOSE]   = {'v', "verbose"},
    [SH_XTRACE]    = {'x', "xtrace"},
    [SH_IGNOREEOF] = {0, "ignoreeof"},
    [SH_NOLOG]     = {0, "nolog"},
    [SH_PIPEFAIL]  = {0, "pipefail"},
    [SH_VI]        = {0, "vi"}
};

static enum sh_option option(char letter, const char *name)
{
    for (int i = 0; i < SH_OPTION_COUNT; ++i) {
        if (name ? spelling[i].name && !strcmp(spelling[i].name, name)
                 : spelling[i].letter == letter)
            return (enum sh_option)i;
    }
    return SH_OPTION_COUNT;
}

/* -c selects a synopsis. Its command string is the first operand, so
   options may follow -c, including in the same argument (XBD 12.1). */
static enum sh_usage operands(struct sh_invocation *inv, int argc, char **argv,
                              int first, bool command, bool standard_input)
{
    inv->name = argv[0];
    if (command) {
        if (first == argc)
            return SH_MISSING_STRING;
        inv->string = argv[first++];
        if (first < argc)
            inv->name = argv[first++];
    } else if (!standard_input && first < argc) {
        inv->name = inv->file = argv[first++];
    }
    inv->count = argc - first;
    inv->arguments = argv + first;
    return SH_USAGE_OK;
}

enum sh_usage sh_parse_arguments(int argc, char **argv, struct sh_invocation *inv,
                                 const char **argument)
{
    *inv = (struct sh_invocation){};
    *argument = nullptr;
    bool command = false, standard_input = false;
    int i = argc ? 1 : 0;
    for (; i < argc; ++i) {
        const char *group = argv[i];
        /* Discard a lone '-' only while scanning options. Any later
           '-' belongs to the operands, including after '--'. */
        if (!strcmp(group, "--") || !strcmp(group, "-")) {
            ++i;
            break;
        }
        bool enable = group[0] == '-';
        if ((!enable && group[0] != '+') || !group[1])
            break;
        *argument = group;
        for (const char *p = group + 1; *p; ++p) {
            if (*p == 'c' && enable) {
                command = true;
                continue;
            }
            if (*p == 's' && enable) {
                standard_input = true;
                continue;
            }
            if (*p == 'i') {
                inv->interactive = enable;
                continue;
            }

            const char *name = nullptr;
            if (*p == 'o') {
                /* XBD 12.1 permits both -o name and -oname. */
                if (p[1])
                    name = p + 1;
                else if (i + 1 < argc)
                    name = argv[++i];
                else
                    return SH_MISSING_NAME;
                *argument = name;
            }
            enum sh_option opt = option(*p, name);
            if (opt == SH_OPTION_COUNT)
                return name ? SH_UNKNOWN_NAME : SH_UNKNOWN_OPTION;
            inv->options[opt] = enable;
            if (name)
                break;
        }
    }
    if (command && standard_input)
        return SH_CONFLICTING_SOURCES;
    return operands(inv, argc, argv, i, command, standard_input);
}
