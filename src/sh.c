#include "options.h"
#include "parser.h"

#include <errno.h>
#include <locale.h>
#include <nl_types.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

enum {
    SH_ERROR = 1,
    SH_USAGE_OR_SYNTAX = 2,
    SH_NOT_EXECUTABLE = 126,
    SH_FILE_NOT_FOUND = 127,
    SH_READ_FAILURE = 128
};

static nl_catd catalog;
static const char *program;

/* Message IDs in set 1 of the sh catalog are independent of enum values. */
static const char *message(int id, const char *english)
{
    return catalog == (nl_catd)-1 ? english : catgets(catalog, 1, id, english);
}

static int usage_error(enum sh_usage error, const char *argument)
{
    const char *text;
    switch (error) {
    case SH_UNKNOWN_OPTION:
        text = message(22, "unknown option");
        break;
    case SH_UNKNOWN_NAME:
        text = message(23, "unknown option name");
        break;
    case SH_MISSING_NAME:
        text = message(24, "missing option name");
        break;
    case SH_MISSING_STRING:
        text = message(25, "-c requires a command string");
        argument = nullptr;
        break;
    case SH_CONFLICTING_SOURCES:
        text = message(26, "-c and -s cannot be combined");
        argument = nullptr;
        break;
    case SH_USAGE_OK:
    default:
        abort();
    }
    fprintf(stderr, "%s: %s", program, text);
    if (argument)
        fprintf(stderr, " '%s'", argument);
    fputc('\n', stderr);
    return SH_USAGE_OR_SYNTAX;
}

static const struct {
    int id, status;
    const char *text;
} lexical_errors[] = {
    [SH_LEX_READ_ERROR] = {1, SH_READ_FAILURE,
        "cannot read commands"},
    [SH_LEX_WRITE_ERROR] = {2, SH_ERROR,
        "cannot write verbose input"},
    [SH_LEX_NUL_BYTE] = {3, SH_ERROR,
        "null byte in shell input"},
    [SH_LEX_ENCODING] = {4, SH_ERROR,
        "invalid character in shell input"},
    [SH_LEX_LOCALE] = {5, SH_ERROR,
        "cannot switch locale"},
    [SH_LEX_NOMEM] = {6, SH_ERROR,
        "out of memory"},
    [SH_LEX_SINGLE_QUOTE] = {7, SH_USAGE_OR_SYNTAX,
        "unterminated single quote"},
    [SH_LEX_DOLLAR_QUOTE] = {8, SH_USAGE_OR_SYNTAX,
        "unterminated dollar-single-quote"},
    [SH_LEX_DOUBLE_QUOTE] = {9, SH_USAGE_OR_SYNTAX,
        "unterminated double quote"},
    [SH_LEX_BACKQUOTE] = {10, SH_USAGE_OR_SYNTAX,
        "unterminated backquote"},
    [SH_LEX_PARAMETER] = {11, SH_USAGE_OR_SYNTAX,
        "unterminated parameter expansion"},
    [SH_LEX_ARITHMETIC] = {12, SH_USAGE_OR_SYNTAX,
        "unterminated arithmetic expansion"},
    [SH_LEX_NESTED_COMMAND] = {13, SH_USAGE_OR_SYNTAX,
        "unterminated command substitution"},
    [SH_LEX_MISSING_DELIMITER] = {14, SH_ERROR,
        "missing here-document terminator"},
    [SH_LEX_NEEDS_GRAMMAR] = {15, SH_ERROR,
        "this form of substitution is not yet supported"},
    [SH_LEX_ESCAPE_UNKNOWN] = {16, SH_ERROR,
        "unknown escape in here-document delimiter"},
    [SH_LEX_ESCAPE_RANGE] = {17, SH_ERROR,
        "octal escape exceeds one byte"},
    [SH_LEX_ESCAPE_ENCODING] = {18, SH_ERROR,
        "escape cannot be encoded in this locale"},
};

static const char *lexical_message(enum sh_lex_result code)
{
    return message(lexical_errors[code].id, lexical_errors[code].text);
}

static int file_status(int error)
{
    switch (error) {
    case ENOENT:
    case ENOTDIR:
        return SH_FILE_NOT_FOUND;
    case ENOEXEC:
        return SH_NOT_EXECUTABLE;
    default:
        return SH_ERROR;
    }
}

static void diagnostic_prefix(const struct sh_invocation *inv, size_t line)
{
    const char *source = program;
    if (inv)
        source = inv->file || inv->string ? inv->name : message(32, "standard input");
    if (line)
        fprintf(stderr, "%s:%zu: ", source, line);
    else
        fprintf(stderr, "%s: ", source);
}

static void report(const struct sh_invocation *inv, size_t line, const char *text)
{
    diagnostic_prefix(inv, line);
    fprintf(stderr, "%s\n", text);
}

static int parse_error(const struct sh_invocation *inv, enum sh_parse_result result,
                       const struct sh_parse_error *error)
{
    if (result == SH_PARSE_SYNTAX) {
        diagnostic_prefix(inv, error->line);
        if (error->expected)
            fprintf(stderr, "%s '%s'\n", message(27, "syntax error, expected"), error->expected);
        else
            fprintf(stderr, "%s\n", message(28, "syntax error"));
        return SH_USAGE_OR_SYNTAX;
    }
    enum sh_lex_result code = result == SH_PARSE_NOMEM ? SH_LEX_NOMEM : error->lexical;
    size_t line = error->line;
    if (code == SH_LEX_READ_ERROR)
        ++line;
    report(inv, line, lexical_message(code));
    return lexical_errors[code].status;
}

static int commands(const struct sh_invocation *inv, struct sh_lexer *lexer)
{
    for (;;) {
        struct sh_syntax tree;
        struct sh_parse_error error;
        enum sh_parse_result result = sh_parse(lexer, &tree, &error);
        if (result == SH_PARSE_END)
            return 0;
        if (result != SH_PARSE_OK)
            return parse_error(inv, result, &error);

        /* Process each complete_command before reading the next one. */
        int status = 0;
        if (!inv->options[SH_NOEXEC]) {
            report(inv, tree.list->pipelines->commands->line,
                   message(19, "only syntax checking with -n is supported"));
            status = SH_ERROR;
        } else if (tree.missing_delimiter_line) {
            report(inv, tree.missing_delimiter_line, lexical_message(SH_LEX_MISSING_DELIMITER));
            status = SH_ERROR;
        }
        sh_syntax_destroy(&tree);
        if (status)
            return status;
    }
}

static int run(const struct sh_invocation *inv, locale_t startup)
{
    /* A FIFO or terminal must be left in blocking mode even when the
       commands themselves come from a file or a string (XCU sh, STDIN). */
    bool from_stdin = !inv->file && !inv->string;
    if (sh_prepare_stdin(stdin) < 0 && (from_stdin || errno != EBADF)) {
        report(nullptr, 0, message(21, "cannot prepare standard input"));
        return SH_ERROR;
    }

    struct sh_input input = {.verbose = inv->options[SH_VERBOSE] ? stderr : nullptr};
    if (inv->file) {
        input.stream = fopen(inv->file, "r");
        if (!input.stream) {
            int error = errno;
            report(inv, 0, strerror(error));
            return file_status(error);
        }
    } else if (inv->string) {
        input.string = inv->string;
    } else {
        input.stream = stdin;
    }

    struct sh_lexer lexer = {.input = &input, .locale = startup};
    int status = commands(inv, &lexer);
    if (inv->file && fclose(input.stream) == EOF && !status) {
        report(inv, 0, strerror(errno));
        status = SH_ERROR;
    }
    sh_input_destroy(&input);
    return status;
}

static int start(int argc, char **argv, bool localized)
{
    struct sh_invocation inv;
    const char *argument;
    enum sh_usage usage = sh_parse_arguments(argc, argv, &inv, &argument);
    if (usage != SH_USAGE_OK)
        return usage_error(usage, argument);

    if (!inv.file && !inv.string && isatty(STDIN_FILENO) && isatty(STDERR_FILENO))
        inv.interactive = true;
    if (!localized) {
        /* A failed setlocale leaves the initial C locale unchanged. */
        if (!inv.interactive) {
            report(nullptr, 0, message(30, "cannot select the requested locale"));
            return SH_ERROR;
        }
        report(nullptr, 0, message(31, "warning: cannot select the requested locale, using C"));
    }
    if (inv.interactive) {
        report(nullptr, 0, message(20, "interactive mode is not yet supported"));
        return SH_ERROR;
    }

    /* Changes to LC_CTYPE after startup must not change token recognition. */
    locale_t startup = duplocale(LC_GLOBAL_LOCALE);
    if (!startup) {
        report(nullptr, 0, message(29, "cannot save the startup locale"));
        return SH_ERROR;
    }
    int status = run(&inv, startup);
    freelocale(startup);
    return status;
}

int main(int argc, char **argv)
{
    program = argc ? argv[0] : "sh";
    bool localized = setlocale(LC_ALL, "") != nullptr;
    catalog = catopen("sh", NL_CAT_LOCALE);
    int status = start(argc, argv, localized);
    if (catalog != (nl_catd)-1)
        catclose(catalog);
    return status;
}
