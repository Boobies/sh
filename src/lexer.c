#include "lexer.h"
#include "characters.h"

#include <errno.h>
#include <limits.h>
#include <stdckdint.h>
#include <stdlib.h>
#include <string.h>
#include <uchar.h>
#include <wctype.h>

struct scan {
    struct sh_lexer *lexer;
    struct sh_token token;
    size_t length;
    size_t capacity;
    wchar_t last;
    bool track_quotes;
    bool protected;
    bool discard_output;  /* From a numeric null to the end of this quote. */
    unsigned char *marks;
    enum sh_lex_result error;
};

static bool member(wint_t c, const wchar_t *set)
{
    return c != WEOF && c != 0 && wcschr(set, (wchar_t)c);
}

static bool name_start(wint_t c)
{
    return member(c, L"_abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ");
}

bool sh_is_name(const char *text, size_t length)
{
    if (!length || !name_start((unsigned char)text[0]))
        return false;
    for (size_t i = 1; i < length; ++i) {
        unsigned char c = (unsigned char)text[i];
        if (!(c >= '0' && c <= '9') && !name_start(c))
            return false;
    }
    return true;
}

bool sh_is_assignment_word(const struct sh_token *token)
{
    return token->kind == SH_TOKEN && token->equal != SIZE_MAX &&
        sh_is_name(token->text, token->equal);
}

/* Decode only on demand. A cached character still points at its original
   bytes, which must survive token recognition without re-encoding. */
static wint_t raw(struct scan *s)
{
    struct sh_lexer *l = s->lexer;
    if (s->error)
        return WEOF;
    if (l->width)
        return (wint_t)l->current;
    if (!l->rest.length) {
        switch (sh_read_line(l->input, &l->rest)) {
        case SH_LINE: break;
        case SH_END: return WEOF;
        case SH_READ_ERROR: s->error = SH_LEX_READ_ERROR; return WEOF;
        case SH_WRITE_ERROR: s->error = SH_LEX_WRITE_ERROR; return WEOF;
        case SH_NUL_BYTE: s->error = SH_LEX_NUL_BYTE; return WEOF;
        }
    }

    size_t n = mbrtowc(&l->current, l->rest.data, l->rest.length, &l->state);
    if (n == (size_t)-1 || n == (size_t)-2) {
        if (MB_CUR_MAX != 1 || !sh_posix_ctype()) {
            s->error = SH_LEX_ENCODING;
            return WEOF;
        }
        l->state = (mbstate_t){};
        l->current = (unsigned char)*l->rest.data;
        n = 1;
    }
    l->width = n;
    return (wint_t)l->current;
}

static void discard(struct sh_lexer *l)
{
    l->rest.data += l->width;
    l->rest.length -= l->width;
    l->width = 0;
}

/* XCU 2.2.1 applies before even an operator or IO_NUMBER is delimited.
   Comments, single quotes and already escaped characters use raw() instead. */
static wint_t peek(struct scan *s)
{
    struct sh_lexer *l = s->lexer;
    wint_t c;
    while ((c = raw(s)) == '\\' && l->rest.length > l->width &&
           l->rest.data[l->width] == '\n') {
        discard(l);
        if (raw(s) == WEOF)
            return WEOF;
        discard(l);
    }
    return c;
}

/* Leave room for a terminator even for an empty here-document. */
static bool reserve(struct scan *s, size_t extra)
{
    size_t length;
    if (ckd_add(&length, s->length, extra) || length == SIZE_MAX) {
        s->error = SH_LEX_NOMEM;
        return false;
    }
    if (!s->token.text || length >= s->capacity) {
        size_t size = 32;
        if ((s->capacity && ckd_mul(&size, s->capacity, 2)) || size <= length)
            size = length + 1;
        char *data = realloc(s->token.text, size);
        if (!data) {
            s->error = SH_LEX_NOMEM;
            return false;
        }
        s->token.text = data;
        if (s->track_quotes) {
            unsigned char *marks = realloc(s->marks, size);
            if (!marks) {
                s->error = SH_LEX_NOMEM;
                return false;
            }
            s->marks = marks;
        }
        s->capacity = size;
    }
    return true;
}

static bool append(struct scan *s, const void *bytes, size_t n)
{
    if (s->discard_output)
        return true;
    if (!reserve(s, n))
        return false;
    memcpy(s->token.text + s->length, bytes, n);
    if (s->marks)
        memset(s->marks + s->length, s->protected, n);
    s->length += n;
    s->token.text[s->length] = '\0';
    return true;
}

static void take(struct scan *s)
{
    struct sh_lexer *l = s->lexer;
    if (!append(s, l->rest.data, l->width))
        return;
    s->last = l->current;
    discard(l);
}

static bool accept(struct scan *s, wint_t c)
{
    if (peek(s) != c)
        return false;
    take(s);
    return true;
}

static bool is_operator(wint_t c)
{
    return member(c, L"\n&();|<>");
}

static void comment(struct scan *s, bool keep)
{
    wint_t c;
    do {
        if (keep)
            take(s);
        else
            discard(s->lexer);
        c = raw(s);
    } while (c != WEOF && c != '\n');
}

static enum sh_token_kind scan_operator(struct scan *s, wint_t c)
{
    take(s);
    switch (c) {
    case '\n': return SH_NEWLINE;
    case '(':  return SH_LPAREN;
    case ')':  return SH_RPAREN;
    case '&':  return accept(s, '&') ? SH_AND_IF : SH_AMP;
    case '|':  return accept(s, '|') ? SH_OR_IF : SH_PIPE;
    case ';':
        if (accept(s, ';')) return SH_DSEMI;
        if (accept(s, '&')) return SH_SEMI_AND;
        return SH_SEMI;
    case '<':
        if (accept(s, '<'))
            return accept(s, '-') ? SH_DLESSDASH : SH_DLESS;
        if (accept(s, '&')) return SH_LESSAND;
        if (accept(s, '>')) return SH_LESSGREAT;
        return SH_LESS;
    case '>':
        if (accept(s, '>')) return SH_DGREAT;
        if (accept(s, '&')) return SH_GREATAND;
        if (accept(s, '|')) return SH_CLOBBER;
        return SH_GREAT;
    }
    abort();
}

/* Delimited text that needs no decisions about nested expansions. The
   spelling, including escapes, is kept for the expansion phase. */
static void delimited(struct scan *s, wint_t delimiter, enum sh_lex_result missing)
{
    take(s);
    for (;;) {
        wint_t c = raw(s);
        if (c == WEOF)
            break;
        take(s);
        if (c == delimiter)
            return;
        if (c == '\\' && missing != SH_LEX_SINGLE_QUOTE) {
            if (raw(s) == WEOF)
                break;
            take(s);
        }
    }
    if (!s->error)
        s->error = missing;
}

static void parameter_name(struct scan *s, bool braced)
{
    wint_t c = peek(s);
    if (name_start(c)) {
        do {
            take(s);
            c = peek(s);
        } while (name_start(c) || iswdigit(c));
    } else if (iswdigit(c)) {
        do {
            take(s);
        } while (braced && iswdigit(peek(s)));
    } else if (member(c, L"@*#?-$!")) {
        take(s);
    }
}

/* Nested expansions can span any number of lines. Keep their contexts on
   the heap so deeply nested input does not exhaust the C call stack. */
enum context {
    OUTER, DOUBLE_QUOTE, PARAMETER, QUOTED_PARAMETER, ARITHMETIC, ARITH_PAREN,
    COMMAND
};

struct frame {
    enum context context;
    size_t word_start;
};

struct stack {
    struct frame *data;
    size_t count;
    size_t capacity;
};

static void push(struct scan *s, struct stack *stack, enum context context)
{
    if (s->error)
        return;
    if (stack->count == stack->capacity) {
        size_t size = 8, bytes;
        if ((stack->capacity && ckd_mul(&size, stack->capacity, 2)) ||
            ckd_mul(&bytes, size, sizeof *stack->data)) {
            s->error = SH_LEX_NOMEM;
            return;
        }
        void *data = realloc(stack->data, bytes);
        if (!data) {
            s->error = SH_LEX_NOMEM;
            return;
        }
        stack->data = data;
        stack->capacity = size;
    }
    stack->data[stack->count++] = (struct frame){context, SIZE_MAX};
}

static void dollar_escape(struct scan *s, locale_t expansion);

/* Only called for quote removal on an already recognized word. */
static void literal(struct scan *s, locale_t escapes)
{
    s->protected = true;
    discard(s->lexer);
    wint_t c;
    while ((c = raw(s)) != WEOF) {
        if (c == '\'') {
            discard(s->lexer);
            break;
        }
        if (escapes && c == '\\') {
            discard(s->lexer);
            dollar_escape(s, escapes);
        } else {
            take(s);
        }
    }
    s->discard_output = false;
}

static void dollar(struct scan *s, struct stack *stack, bool quoted, locale_t expansion)
{
    size_t before = s->length;
    take(s);
    if (!quoted && peek(s) == '\'') {
        if (!stack->count) {
            s->token.quoted = true;
            if (expansion) {
                s->length = before;
                literal(s, expansion);
                return;
            }
        }
        delimited(s, '\'', SH_LEX_DOLLAR_QUOTE);
    } else if (accept(s, '{')) {
        parameter_name(s, true);
        /* In a substring pattern the surrounding double quotes have no
           effect on special characters (XCU 2.2.3). */
        bool pattern = member(peek(s), L"#%");
        push(s, stack, quoted && !pattern ? QUOTED_PARAMETER : PARAMETER);
    } else if (accept(s, '(')) {
        push(s, stack, accept(s, '(') ? ARITHMETIC : COMMAND);
    } else {
        parameter_name(s, false);
    }
}

/* In a command substitution, tokenize delimiters and comments in a fresh
   context. Keep their spelling in the enclosing word. Return false to scan
   a word character using the same quoting rules as at the top level. */
static bool command_boundary(struct scan *s, struct stack *stack, wint_t c)
{
    struct frame *frame = &stack->data[stack->count - 1];
    if (!iswblank(c) && !is_operator(c)) {
        if (frame->word_start == SIZE_MAX) {
            if (c == '#') {
                comment(s, true);
                return true;
            }
            frame->word_start = s->length;
        }
        return false;
    }

    /* A case pattern can end with an unmatched ')'. Only the grammar
       can tell whether this word introduces a case clause. */
    if (frame->word_start != SIZE_MAX &&
        strcmp(s->token.text + frame->word_start, "case") == 0) {
        s->error = SH_LEX_NEEDS_GRAMMAR;
        return true;
    }
    frame->word_start = SIZE_MAX;
    if (iswblank(c)) {
        take(s);
        return true;
    }
    enum sh_token_kind op = scan_operator(s, c);
    if (op == SH_LPAREN)
        push(s, stack, COMMAND);
    else if (op == SH_RPAREN)
        --stack->count;
    else if (!s->error && (op == SH_DLESS || op == SH_DLESSDASH))
        s->error = SH_LEX_NEEDS_GRAMMAR;
    return true;
}

static enum sh_lex_result unfinished(enum context ctx)
{
    switch (ctx) {
    case OUTER:            return SH_LEX_OK;
    case DOUBLE_QUOTE:     return SH_LEX_DOUBLE_QUOTE;
    case COMMAND:          return SH_LEX_NESTED_COMMAND;
    case ARITHMETIC:
    case ARITH_PAREN:      return SH_LEX_ARITHMETIC;
    case PARAMETER:
    case QUOTED_PARAMETER: return SH_LEX_PARAMETER;
    }
    abort();
}

static void backslash(struct scan *s, enum context ctx, bool quoted, bool unquote)
{
    size_t before = s->length;
    take(s);
    wint_t next = raw(s);
    /* At EOF the backslash stays in the word until quote removal.
       scan_word checks for any unfinished enclosing construct. */
    if (next == WEOF) {
        if (unquote)
            s->length = before;
        return;
    }

    /* A backslash in double quotes only escapes specific characters.
       Keep the others available for delimiter matching, e.g. in $((...)). */
    if (!quoted || member(next, L"$`\\") ||
        (next == '"' && (ctx == DOUBLE_QUOTE || ctx == QUOTED_PARAMETER)) ||
        (next == '}' && ctx == QUOTED_PARAMETER)) {
        if (unquote)
            s->length = before;
        take(s);
    }
}

/* A non-null expansion locale requests rule 3 quote removal. Only remove
   quotes at the word level. A nested substitution retains its spelling. */
static void scan_word(struct scan *s, locale_t expansion)
{
    struct stack stack = {};
    bool braced = peek(s) == '{';
    for (;;) {
        enum context ctx = stack.count ? stack.data[stack.count - 1].context : OUTER;
        bool arithmetic = ctx == ARITHMETIC || ctx == ARITH_PAREN;
        bool quoted = ctx == DOUBLE_QUOTE || ctx == QUOTED_PARAMETER || arithmetic;
        wint_t c = peek(s);
        if (s->error)
            break;
        if (c == WEOF) {
            s->error = unfinished(ctx);
            break;
        }
        /* An outer double quote protects all bytes of an embedded unit.
           A backslash outside quotes protects the following character. */
        if (s->track_quotes)
            s->protected = stack.count ? stack.data[0].context == DOUBLE_QUOTE : c == '\\';
        if (ctx == COMMAND && command_boundary(s, &stack, c))
            continue;
        if (ctx == OUTER && (iswblank(c) || is_operator(c))) {
            if (c == '<' || c == '>') {
                if (braced && s->length >= 3 && s->last == '}')
                    s->token.kind = SH_IO_LOCATION;
                else if (strspn(s->token.text, "0123456789") == s->length)
                    s->token.kind = SH_IO_NUMBER;
            }
            break;
        }

        if (ctx == OUTER) {
            if (c == '=' && s->token.equal == SIZE_MAX)
                s->token.equal = s->length;
            if (member(c, L"'\"\\"))
                s->token.quoted = true;
        }
        bool unquote = expansion && (!stack.count ||
                                    (stack.count == 1 && ctx == DOUBLE_QUOTE));
        if (c == '\\') {
            backslash(s, ctx, quoted, unquote);
        } else if (unquote && !quoted && c == '\'') {
            literal(s, (locale_t)0);
        } else if (c == '$') {
            dollar(s, &stack, quoted, expansion);
        } else if (c == '`') {
            delimited(s, '`', SH_LEX_BACKQUOTE);
        } else if (!quoted && c == '\'') {
            delimited(s, '\'', SH_LEX_SINGLE_QUOTE);
        } else if (c == '"' && !arithmetic) {
            /* Inner double quotes in a quoted parameter expansion form
               their own pair, so '}' within that pair is literal. */
            if (unquote)
                discard(s->lexer);
            else
                take(s);
            if (ctx == DOUBLE_QUOTE)
                --stack.count;
            else
                push(s, &stack, DOUBLE_QUOTE);
        } else if (c == '}' && (ctx == PARAMETER || ctx == QUOTED_PARAMETER)) {
            take(s);
            --stack.count;
        } else if (arithmetic && c == '(') {
            take(s);
            push(s, &stack, ARITH_PAREN);
        } else if (arithmetic && c == ')') {
            take(s);
            if (ctx == ARITHMETIC) {
                wint_t next = peek(s);
                if (next == ')')
                    take(s);
                else if (!s->error)
                    s->error = next == WEOF ? SH_LEX_ARITHMETIC : SH_LEX_NEEDS_GRAMMAR;
            }
            --stack.count;
        } else {
            take(s);
        }
    }
    free(stack.data);
}

static void scan_token(struct scan *s)
{
    wint_t c;
    for (;;) {
        c = peek(s);
        if (c == WEOF) {
            if (!s->error)
                s->error = SH_LEX_END;
            return;
        }
        if (iswblank(c)) {
            discard(s->lexer);
        } else if (c == '#') {
            comment(s, false);
        } else {
            break;
        }
    }
    s->token.line = s->lexer->input->number;
    if (is_operator(c))
        s->token.kind = scan_operator(s, c);
    else
        scan_word(s, (locale_t)0);
}

static enum sh_lex_result finish(struct scan *s, locale_t previous)
{
    int saved = errno;
    if (!uselocale(previous))
        s->error = SH_LEX_LOCALE;
    else
        errno = saved;
    if (s->error) {
        free(s->token.text);
        free(s->marks);
    }
    return s->error;
}

enum sh_lex_result sh_lex(struct sh_lexer *lexer, struct sh_token *token)
{
    locale_t previous = uselocale(lexer->locale);
    if (!previous)
        return SH_LEX_LOCALE;
    struct scan s = {.lexer = lexer, .token = {.equal = SIZE_MAX}};
    scan_token(&s);
    if (!finish(&s, previous))
        *token = s.token;
    return s.error;
}

static unsigned digit_value(wint_t c)
{
    if (c >= '0' && c <= '9')
        return c - '0';
    const wchar_t *letters = L"abcdefABCDEF";
    if (member(c, letters))
        return 10 + (unsigned)(wcschr(letters, (wchar_t)c) - letters) % 6;
    return 16;
}

/* Map stty's ^c table to Unicode control characters without assuming the
   execution character set is ASCII. The input locale governs recognition,
   but the locale at expansion time governs the resulting encoding. */
static void control_escape(struct scan *s, locale_t expansion, bool esc)
{
    char32_t code = 0x1b;
    if (!esc) {
        wint_t c = raw(s);
        if (s->error)
            return;
        const wchar_t *lower = L"abcdefghijklmnopqrstuvwxyz";
        const wchar_t *upper = L"ABCDEFGHIJKLMNOPQRSTUVWXYZ[\\]^_";
        if (member(c, lower))
            code = 1 + (char32_t)(wcschr(lower, (wchar_t)c) - lower);
        else if (member(c, upper))
            code = 1 + (char32_t)(wcschr(upper, (wchar_t)c) - upper);
        else if (c == '?')
            code = 0x7f;
        else {
            s->error = SH_LEX_ESCAPE_UNKNOWN;
            return;
        }
        discard(s->lexer);
        if (c == '\\') {
            if (raw(s) != '\\') {
                if (!s->error)
                    s->error = SH_LEX_ESCAPE_UNKNOWN;
                return;
            }
            discard(s->lexer);
        }
    }

    locale_t input = uselocale(expansion);
    if (!input) {
        s->error = SH_LEX_LOCALE;
        return;
    }
    char bytes[MB_LEN_MAX];
    mbstate_t state = {};
    size_t n = c32rtomb(bytes, code, &state);
    if (!uselocale(input))
        s->error = SH_LEX_LOCALE;
    else if (n == (size_t)-1)
        s->error = SH_LEX_ESCAPE_ENCODING;
    else
        append(s, bytes, n);
}

/* XCU 2.2.4. The backslash has been consumed. Numeric escapes supply a
   byte directly, even when it is only part of a multibyte character. */
static void dollar_escape(struct scan *s, locale_t expansion)
{
    wint_t c = raw(s);
    if (c == WEOF)
        return;
    unsigned value;
    const wchar_t *escapes = L"\"'\\abfnrtv";
    if (member(c, escapes)) {
        const char *bytes = "\"'\\\a\b\f\n\r\t\v";
        value = (unsigned char)bytes[wcschr(escapes, (wchar_t)c) - escapes];
        discard(s->lexer);
    } else if (c == 'x' || digit_value(c) < 8) {
        unsigned base = c == 'x' ? 16 : 8;
        unsigned limit = c == 'x' ? 2 : 3;
        if (c == 'x')
            discard(s->lexer);
        value = 0;
        unsigned digits = 0;
        while (digits < limit) {
            unsigned digit = digit_value(raw(s));
            if (digit >= base)
                break;
            value = base * value + digit;
            discard(s->lexer);
            ++digits;
        }
        if (s->error)
            return;
        if (!digits) {
            s->error = SH_LEX_ESCAPE_UNKNOWN;
            return;
        }
        if (value > UCHAR_MAX) {
            s->error = SH_LEX_ESCAPE_RANGE;
            return;
        }
        if (!value) {
            /* Still evaluate later escapes, including any errors, until
               the unescaped closing quote (XCU 2.2.4). */
            s->discard_output = true;
            return;
        }
    } else if (c == 'c' || c == 'e') {
        discard(s->lexer);
        control_escape(s, expansion, c == 'e');
        return;
    } else {
        s->error = SH_LEX_ESCAPE_UNKNOWN;
        return;
    }
    unsigned char byte = (unsigned char)value;
    if (!s->error)
        append(s, &byte, 1);
}

static void remove_quotes(struct scan *s, locale_t expansion)
{
    if (!reserve(s, 0))
        return;
    scan_word(s, expansion);
    s->token.text[s->length] = '\0';
}

enum sh_lex_result sh_remove_quotes(const struct sh_token *word, locale_t syntax,
                                    struct sh_field *field)
{
    locale_t previous = uselocale(syntax);
    if (!previous)
        return SH_LEX_LOCALE;
    struct sh_input input = {.string = word->text};
    struct sh_lexer spelling = {.input = &input};
    struct scan s = {.lexer = &spelling, .track_quotes = true};
    remove_quotes(&s, previous);
    if (!finish(&s, previous))
        *field = (struct sh_field){.text = s.token.text, .quoted = s.marks,
                                   .length = s.length};
    return s.error;
}

void sh_field_destroy(struct sh_field *field)
{
    free(field->text);
    free(field->quoted);
    *field = (struct sh_field){};
}

/* Scan logical lines, comparing the delimiter before reading any part
   of the following line. Body expansions belong to redirection evaluation. */
static void scan_body(struct scan *s, const char *delimiter, bool quoted, bool strip_tabs)
{
    if (!reserve(s, 0))
        return;
    const size_t length = strlen(delimiter);
    size_t start = 0;
    for (;;) {
        wint_t c = raw(s);
        if (s->error)
            return;
        if (c == '\n' || c == WEOF) {
            /* Only a command_string supplies a newline at end of input. */
            if ((c == '\n' || (s->lexer->input->string && !s->lexer->end_as_newline)) &&
                s->length - start == length &&
                memcmp(s->token.text + start, delimiter, length) == 0) {
                if (c == '\n')
                    discard(s->lexer);
                else
                    s->lexer->end_as_newline = true;
                s->token.text[start] = '\0';
                return;
            }
            if (c == WEOF) {
                s->error = SH_LEX_MISSING_DELIMITER;
                return;
            }
            take(s);
            start = s->length;
        } else if (!quoted && c == '\\') {
            size_t before = s->length;
            take(s);
            c = raw(s);
            if (c == '\n') {
                s->length = before;
                discard(s->lexer);
            } else if (c == '\\') {
                /* The second backslash cannot escape a newline. */
                take(s);
            }
        } else if (strip_tabs && c == '\t' && s->length == start) {
            discard(s->lexer);
        } else {
            take(s);
        }
    }
}

enum sh_lex_result sh_lex_here_document(struct sh_lexer *lexer,
                                        const struct sh_token *word,
                                        bool strip_tabs, char **body)
{
    locale_t previous = uselocale(lexer->locale);
    if (!previous)
        return SH_LEX_LOCALE;
    struct sh_input input = {.string = word->text};
    struct sh_lexer spelling = {.input = &input};
    struct scan delimiter = {.lexer = &spelling};
    const char *text = word->text;
    if (word->quoted) {
        remove_quotes(&delimiter, previous);
        text = delimiter.token.text;
    }
    struct scan s = {.lexer = lexer, .error = delimiter.error};
    if (!s.error)
        scan_body(&s, text, word->quoted, strip_tabs);
    free(delimiter.token.text);
    if (!finish(&s, previous))
        *body = s.token.text;
    return s.error;
}
