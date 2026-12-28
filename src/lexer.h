#ifndef SH_LEXER_H
#define SH_LEXER_H

#include "input.h"

#include <locale.h>
#include <stdint.h>
#include <wchar.h>

/* XCU 2.10.1. The grammar determines how to interpret a TOKEN. */
enum sh_token_kind {
    SH_TOKEN, SH_IO_NUMBER, SH_IO_LOCATION,
    SH_NEWLINE, SH_AMP, SH_LPAREN, SH_RPAREN, SH_SEMI, SH_PIPE,
    SH_AND_IF, SH_OR_IF, SH_DSEMI, SH_SEMI_AND,
    SH_LESS, SH_GREAT, SH_DLESS, SH_DGREAT, SH_LESSAND, SH_GREATAND,
    SH_LESSGREAT, SH_DLESSDASH, SH_CLOBBER
};

struct sh_token {
    enum sh_token_kind kind;
    char *text;
    size_t line;
    size_t equal;  /* Byte offset of first outer, unquoted '=' or SIZE_MAX. */
    bool quoted;
};

/* Initialize input and locale. Borrow the shell's saved startup locale, even
   for new inputs opened after a change to LC_CTYPE (XCU 2.5.3). */
struct sh_lexer {
    struct sh_input *input;
    locale_t locale;
    struct sh_line rest;
    mbstate_t state;
    wchar_t current;
    size_t width;
    bool end_as_newline;  /* Already consumed the end of command_string. */
};

enum sh_lex_result {
    SH_LEX_OK,
    SH_LEX_END,
    SH_LEX_READ_ERROR,
    SH_LEX_WRITE_ERROR,
    SH_LEX_NUL_BYTE,
    SH_LEX_ENCODING,
    SH_LEX_LOCALE,
    SH_LEX_NOMEM,
    SH_LEX_SINGLE_QUOTE,
    SH_LEX_DOLLAR_QUOTE,
    SH_LEX_DOUBLE_QUOTE,
    SH_LEX_BACKQUOTE,
    SH_LEX_PARAMETER,
    SH_LEX_ARITHMETIC,
    SH_LEX_NESTED_COMMAND,
    SH_LEX_MISSING_DELIMITER,
    SH_LEX_NEEDS_GRAMMAR,
    /* Dollar-single-quote expansion errors, never returned by sh_lex. */
    SH_LEX_ESCAPE_UNKNOWN,
    SH_LEX_ESCAPE_RANGE,
    SH_LEX_ESCAPE_ENCODING
};

/* Only SH_LEX_OK transfers ownership of token->text to the caller.
   Stop scanning this input on any other result. */
enum sh_lex_result sh_lex(struct sh_lexer *lexer, struct sh_token *token);

/* XCU 2.2.4 and 2.6.7. For words requiring only dollar-single-quote
   processing and quote removal. Each byte of a quoted character has a
   nonzero mark at the same offset in quoted. The caller owns the field
   on SH_LEX_OK, including an empty field. */
struct sh_field {
    char *text;
    unsigned char *quoted;
    size_t length;
};

enum sh_lex_result sh_remove_quotes(const struct sh_token *word, locale_t syntax,
                                    struct sh_field *field);
void sh_field_destroy(struct sh_field *field);

/* XCU 2.7.4. Call after the NEWLINE that starts a here-document. On
   success the caller owns the unexpanded body, excluding the delimiter. */
enum sh_lex_result sh_lex_here_document(struct sh_lexer *lexer,
                                        const struct sh_token *word,
                                        bool strip_tabs, char **body);

/* XBD 3.216, applied to a byte span so assignment prefixes need no copy. */
bool sh_is_name(const char *text, size_t length);

/* XCU 2.10.2 rule 7b. Only apply when parsing a command prefix. */
bool sh_is_assignment_word(const struct sh_token *token);

#endif
