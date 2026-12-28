#include "options.h"

#undef NDEBUG
#include <assert.h>
#include <stdcountof.h>
#include <string.h>

static struct sh_invocation parse(int argc, char **argv)
{
    struct sh_invocation inv;
    const char *argument;
    assert(sh_parse_arguments(argc, argv, &inv, &argument) == SH_USAGE_OK);
    assert(inv.arguments + inv.count == argv + argc);
    assert(!inv.arguments[inv.count]);
    return inv;
}

static void sources(void)
{
    char *standard[] = {"shell", "-n", nullptr};
    struct sh_invocation inv = parse(countof(standard) - 1, standard);
    assert(!inv.file && !inv.string && inv.name == standard[0]);
    assert(!inv.count && !inv.interactive && inv.options[SH_NOEXEC]);

    char *args[] = {"shell", "-ns", "--", "-i", "file", nullptr};
    inv = parse(countof(args) - 1, args);
    assert(!inv.file && !inv.string && inv.name == args[0]);
    assert(!inv.interactive && inv.arguments == args + 3 && inv.count == 2);

    char *file[] = {"shell", "-n", "my file", "-c", "-i", nullptr};
    inv = parse(countof(file) - 1, file);
    assert(!inv.string && inv.file == file[2] && inv.name == inv.file);
    assert(!inv.interactive && inv.arguments == file + 3 && inv.count == 2);

    char *dash[] = {"shell", "-n", "-", "-script", nullptr};
    inv = parse(countof(dash) - 1, dash);
    assert(inv.file == dash[3] && !inv.count);

    char *literal[] = {"shell", "-n", "--", "-", "-", nullptr};
    inv = parse(countof(literal) - 1, literal);
    assert(inv.file == literal[3] && inv.arguments == literal + 4 && inv.count == 1);
    char *after[] = {"shell", "-nc", "cmd", "-", "-", nullptr};
    inv = parse(countof(after) - 1, after);
    assert(inv.name == after[3] && inv.arguments == after + 4 && inv.count == 1);

    char *command[] = {"shell", "-cn", "--", "+cmd", "label", "-s", "", nullptr};
    inv = parse(countof(command) - 1, command);
    assert(!inv.file && inv.string == command[3] && inv.name == command[4]);
    assert(inv.options[SH_NOEXEC] && inv.count == 2 && inv.arguments == command + 5);

    char *empty[] = {"shell", "-c", "-n", "", nullptr};
    inv = parse(countof(empty) - 1, empty);
    assert(!inv.file && inv.string == empty[3] && inv.name == empty[0]);
    assert(!inv.count && inv.options[SH_NOEXEC]);
}

static void settings(void)
{
    char *letters[] = {"sh", "-abCefhimnuvx", nullptr};
    struct sh_invocation inv = parse(countof(letters) - 1, letters);
    assert(inv.interactive);
    assert(inv.options[SH_ALLEXPORT] && inv.options[SH_NOTIFY] && inv.options[SH_NOCLOBBER]);
    assert(inv.options[SH_ERREXIT] && inv.options[SH_NOGLOB] && inv.options[SH_HASH]);
    assert(inv.options[SH_MONITOR] && inv.options[SH_NOEXEC] && inv.options[SH_NOUNSET]);
    assert(inv.options[SH_VERBOSE] && inv.options[SH_XTRACE]);
    assert(!inv.options[SH_IGNOREEOF] && !inv.options[SH_NOLOG]);
    assert(!inv.options[SH_PIPEFAIL] && !inv.options[SH_VI]);

    char *names[] = {"sh", "-co", "allexport", "-oerrexit", "-o", "ignoreeof",
                     "-omonitor", "-onoclobber", "-onoglob", "-onoexec", "-onolog",
                     "-onotify", "-onounset", "-opipefail", "-overbose", "-ovi",
                     "-oxtrace", "cmd", nullptr};
    inv = parse(countof(names) - 1, names);
    assert(!inv.interactive && !strcmp(inv.string, "cmd"));
    for (int i = 0; i < SH_OPTION_COUNT; ++i)
        if (i != SH_HASH)
            assert(inv.options[i]);

    char *disable[] = {"sh", "-o", "verbose", "-o", "noexec", "+overbose", nullptr};
    inv = parse(countof(disable) - 1, disable);
    assert(!inv.options[SH_VERBOSE] && inv.options[SH_NOEXEC]);

    char *cancel[] = {"sh", "-in", "+i", "script", nullptr};
    inv = parse(countof(cancel) - 1, cancel);
    assert(!inv.interactive && inv.file == cancel[3]);

    char *repeat[] = {"sh", "-nncc", "+n", "-overbose", "+v", "-o", "noexec", ":", nullptr};
    inv = parse(countof(repeat) - 1, repeat);
    assert(inv.options[SH_NOEXEC] && !inv.options[SH_VERBOSE] && inv.string == repeat[7]);

    char *last[] = {"sh", "-nss", "+onoexec", "-v", "+v", "-v", "arg", nullptr};
    inv = parse(countof(last) - 1, last);
    assert(!inv.options[SH_NOEXEC] && inv.options[SH_VERBOSE] && inv.arguments == last + 6);
}

static void errors(void)
{
    struct sh_invocation inv;
    const char *arg;
    char *unknown[] = {"sh", "-nZ", nullptr};
    assert(sh_parse_arguments(2, unknown, &inv, &arg) == SH_UNKNOWN_OPTION);
    assert(arg == unknown[1]);
    char *bad_name[] = {"sh", "+o", "hashall", nullptr};
    assert(sh_parse_arguments(3, bad_name, &inv, &arg) == SH_UNKNOWN_NAME);
    assert(arg == bad_name[2]);
    char *missing[] = {"sh", "-nc", "--", nullptr};
    assert(sh_parse_arguments(3, missing, &inv, &arg) == SH_MISSING_STRING);
    char *no_name[] = {"sh", "-no", nullptr};
    assert(sh_parse_arguments(2, no_name, &inv, &arg) == SH_MISSING_NAME);
    assert(arg == no_name[1]);
    char *both[] = {"sh", "-ncs", "cmd", nullptr};
    assert(sh_parse_arguments(3, both, &inv, &arg) == SH_CONFLICTING_SOURCES);
}

int main(void)
{
    sources();
    settings();
    errors();
}
