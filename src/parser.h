#ifndef SH_PARSER_H
#define SH_PARSER_H

#include "lexer.h"
#include "redirect.h"

/* All words retain their original spelling until expansion (XCU 2.10). */
struct sh_word {
    struct sh_token token;
    struct sh_word *next;
};

struct sh_redirect {
    struct sh_word *source;  /* Optional IO_NUMBER or IO_LOCATION. */
    enum sh_token_kind op;
    struct sh_word *target;
    enum sh_redirect_error error;
    /* For << and <<- only. Expand at evaluation if target is unquoted. */
    char *body;
    struct sh_redirect *next;
};

/* Each list is a sequence of AND-OR lists. The connector on a pipeline
   relates it to the preceding pipeline in the same AND-OR list. */
struct sh_and_or {
    struct sh_pipeline *pipelines;
    bool asynchronous;
    struct sh_and_or *next;
};

enum sh_connector { SH_FIRST, SH_AND, SH_OR };

enum sh_negation { SH_NOT_NEGATED, SH_NEGATE_PIPELINE };

struct sh_pipeline {
    enum sh_connector connector;
    enum sh_negation negation;
    struct sh_command *commands;
    struct sh_pipeline *next;
};

struct sh_branch {
    struct sh_and_or *condition;  /* Null for else. */
    struct sh_and_or *body;
    struct sh_branch *next;
};

struct sh_case_item {
    struct sh_word *patterns;
    struct sh_and_or *body;
    bool fallthrough;
    struct sh_case_item *next;
};

enum sh_command_kind {
    SH_SIMPLE, SH_SUBSHELL, SH_BRACE_GROUP, SH_IF, SH_WHILE, SH_UNTIL,
    SH_FOR, SH_CASE, SH_FUNCTION, SH_TIME
};

struct sh_command {
    enum sh_command_kind kind;
    size_t line;
    /* Applied once around the entire command, including timing reports. */
    struct sh_redirect *redirects;
    struct sh_command *next;  /* Next command in the pipeline. */
    union {
        struct {
            struct sh_word *assignments;
            struct sh_word *words;
        } simple;
        struct sh_and_or *group;
        struct sh_branch *branches;  /* if, while, until */
        struct {
            struct sh_word *name;
            bool explicit_in;  /* An empty word list differs from omitted in. */
            struct sh_word *words;
            struct sh_and_or *body;
        } for_loop;
        struct {
            struct sh_word *subject;
            struct sh_case_item *items;
        } case_clause;
        struct {
            struct sh_word *name;
            struct sh_command *body;
        } function;
        struct {
            struct sh_word *words;  /* time and its literal options. */
            struct sh_command *operand;  /* Required, and may itself be SH_TIME. */
        } timed;
    };
};

struct sh_syntax {
    struct sh_and_or *list;
    struct sh_storage *storage;
    /* First unterminated here-document, for -n without walking the tree. */
    size_t missing_delimiter_line;
};

enum sh_parse_result {
    SH_PARSE_OK,
    SH_PARSE_END,
    SH_PARSE_SYNTAX,
    SH_PARSE_LEX_ERROR,
    SH_PARSE_EXPANSION_ERROR,  /* Processing a here-document delimiter. */
    SH_PARSE_NOMEM
};

struct sh_parse_error {
    size_t line;
    enum sh_lex_result lexical;
    const char *expected;  /* A required literal token, if applicable. */
};

/* Read one complete_command, including its terminating newline if present.
   The caller owns the tree on SH_PARSE_OK. On failure it is empty. */
enum sh_parse_result sh_parse(struct sh_lexer *lexer, struct sh_syntax *tree,
                              struct sh_parse_error *error);
void sh_syntax_destroy(struct sh_syntax *tree);

#endif
