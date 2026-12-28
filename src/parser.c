#include "parser.h"

#include <setjmp.h>
#include <stdcountof.h>
#include <stdlib.h>
#include <string.h>

/* Every node in a complete command has the same lifetime. A flat chain
   also releases a partial tree on error without walking nested commands. */
struct sh_storage {
    alignas(max_align_t) struct sh_storage *next;
    char **text;  /* Owned string within this node, if any. */
};

void sh_syntax_destroy(struct sh_syntax *tree)
{
    while (tree->storage) {
        struct sh_storage *item = tree->storage;
        tree->storage = item->next;
        if (item->text)
            free(*item->text);
        free(item);
    }
    *tree = (struct sh_syntax){};
}

struct parser {
    struct sh_lexer *lexer;
    struct sh_syntax *tree;
    struct sh_parse_error *error;
    struct sh_token token;
    bool ready;
    bool end;
    struct frame *frame;
    struct sh_word *saved;
    enum sh_parse_result result;
    jmp_buf failure;
};

[[noreturn]] static void fail_at(struct parser *p, enum sh_parse_result result, size_t line)
{
    p->error->line = line;
    p->result = result;
    longjmp(p->failure, 1);
}

[[noreturn]] static void fail(struct parser *p, enum sh_parse_result result)
{
    fail_at(p, result, p->ready ? p->token.line : p->lexer->input->number);
}

[[noreturn]] static void syntax(struct parser *p, const char *expected)
{
    p->error->expected = expected;
    fail(p, SH_PARSE_SYNTAX);
}

/* Only fixed-size node types are allocated here. */
static void *node(struct parser *p, size_t size)
{
    struct sh_storage *item = malloc(sizeof *item + size);
    if (!item)
        fail(p, SH_PARSE_NOMEM);
    *item = (struct sh_storage){.next = p->tree->storage};
    p->tree->storage = item;
    return item + 1;
}

[[noreturn]] static void lex_error(struct parser *p, enum sh_lex_result result)
{
    p->error->lexical = result;
    fail(p, result == SH_LEX_NOMEM ? SH_PARSE_NOMEM : SH_PARSE_LEX_ERROR);
}

static void read_token(struct parser *p)
{
    enum sh_lex_result result = sh_lex(p->lexer, &p->token);
    if (result == SH_LEX_END)
        p->end = true;
    else if (result != SH_LEX_OK)
        lex_error(p, result);
    else
        p->ready = true;
}

/* Consuming a token never fetches the next one. In particular we must be
   able to return immediately after a complete_command's newline (XCU 2.3). */
static int peek(struct parser *p)
{
    if (!p->ready) {
        if (p->saved) {
            struct sh_word *w = p->saved;
            p->saved = w->next;
            p->token = w->token;
            p->ready = true;
            free(w);
        } else if (!p->end) {
            read_token(p);
        }
    }
    return p->ready ? (int)p->token.kind : EOF;
}

static void consume(struct parser *p)
{
    free(p->token.text);
    p->token = (struct sh_token){};
    p->ready = false;
}

/* XCU 2.3. After io_here, save the rest of the line through NEWLINE.
   Process these tokens only after reading the body. Any further io_here
   among them starts its body immediately after the previous delimiter. */
static void here_document(struct parser *p, struct sh_redirect *r)
{
    if (!p->saved && !p->end) {
        struct sh_word **next = &p->saved;
        for (;;) {
            read_token(p);
            if (p->end)
                break;
            struct sh_word *w = malloc(sizeof *w);
            if (!w)
                fail(p, SH_PARSE_NOMEM);
            *w = (struct sh_word){.token = p->token};
            p->token = (struct sh_token){};
            p->ready = false;
            *next = w;
            if (w->token.kind == SH_NEWLINE)
                break;
            next = &w->next;
        }
    }
    enum sh_lex_result result = p->end ? SH_LEX_MISSING_DELIMITER : sh_lex_here_document(
        p->lexer, &r->target->token, r->op == SH_DLESSDASH, &r->body);
    switch (result) {
    case SH_LEX_OK:
        break;
    case SH_LEX_MISSING_DELIMITER:
        /* XCU 2.8.1 distinguishes redirection errors by command type.
           Keep the error on its redirection and finish the saved grammar. */
        r->error = SH_REDIRECT_MISSING_DELIMITER;
        if (!p->tree->missing_delimiter_line)
            p->tree->missing_delimiter_line = r->target->token.line;
        p->end = true;
        break;
    case SH_LEX_ESCAPE_UNKNOWN:
    case SH_LEX_ESCAPE_RANGE:
    case SH_LEX_ESCAPE_ENCODING:
        /* Saved tokens or an earlier body may have advanced the input. */
        p->error->lexical = result;
        fail_at(p, SH_PARSE_EXPANSION_ERROR, r->target->token.line);
    default:
        lex_error(p, result);
    }
}

static bool accept(struct parser *p, int kind)
{
    if (peek(p) != kind)
        return false;
    consume(p);
    return true;
}

static bool at(struct parser *p, const char *literal)
{
    return peek(p) == SH_TOKEN && strcmp(p->token.text, literal) == 0;
}

static bool keyword(struct parser *p, const char *literal)
{
    if (!at(p, literal))
        return false;
    consume(p);
    return true;
}

static void require_keyword(struct parser *p, const char *literal)
{
    if (!keyword(p, literal))
        syntax(p, literal);
}

static bool linebreak(struct parser *p)
{
    if (!accept(p, SH_NEWLINE))
        return false;
    while (accept(p, SH_NEWLINE))
        continue;
    return true;
}

/* Transfer the current token's text to the tree. */
static struct sh_word *save_word(struct parser *p)
{
    struct sh_word *w = node(p, sizeof *w);
    *w = (struct sh_word){.token = p->token};
    p->tree->storage->text = &w->token.text;
    p->token = (struct sh_token){};
    p->ready = false;
    return w;
}

static struct sh_word *word(struct parser *p)
{
    if (peek(p) != SH_TOKEN)
        syntax(p, nullptr);
    return save_word(p);
}

static bool name(struct parser *p)
{
    return peek(p) == SH_TOKEN && sh_is_name(p->token.text, strlen(p->token.text));
}

static bool redirect_op(int kind)
{
    switch (kind) {
    case SH_LESS: case SH_GREAT: case SH_DLESS: case SH_DGREAT:
    case SH_LESSAND: case SH_GREATAND: case SH_LESSGREAT:
    case SH_DLESSDASH: case SH_CLOBBER:
        return true;
    default:
        return false;
    }
}

static struct sh_redirect *redirect(struct parser *p)
{
    struct sh_word *source = nullptr;
    int kind = peek(p);
    if (kind == SH_IO_LOCATION) {
        /* XCU 2.10.1 recognizes the braces. Require a literal shell name
           between them before reading the operator or its operand. */
        const char *text = p->token.text;
        if (p->token.quoted || !sh_is_name(text + 1, strlen(text) - 2))
            syntax(p, nullptr);
    }
    if (kind == SH_IO_NUMBER || kind == SH_IO_LOCATION)
        source = save_word(p);
    if (!redirect_op(peek(p))) {
        if (source)
            syntax(p, nullptr);
        return nullptr;
    }

    struct sh_redirect *r = node(p, sizeof *r);
    *r = (struct sh_redirect){.source = source, .op = p->token.kind};
    p->tree->storage->text = &r->body;
    consume(p);
    r->target = word(p);
    if (r->op == SH_DLESS || r->op == SH_DLESSDASH)
        here_document(p, r);
    return r;
}

static void redirect_list(struct parser *p, struct sh_command *cmd)
{
    struct sh_redirect **next = &cmd->redirects;
    while ((*next = redirect(p)))
        next = &(*next)->next;
}

/* Rule 7b applies only until the first command word. Redirections may
   be interspersed with either assignments or arguments. */
static void simple(struct parser *p, struct sh_command *cmd, struct sh_word *first)
{
    cmd->kind = SH_SIMPLE;
    cmd->simple.words = first;
    struct sh_word **args = first ? &first->next : &cmd->simple.words;
    struct sh_word **assignments = &cmd->simple.assignments;
    struct sh_redirect **redirects = &cmd->redirects;
    for (;;) {
        if (peek(p) == SH_TOKEN) {
            if (!cmd->simple.words && sh_is_assignment_word(&p->token)) {
                *assignments = save_word(p);
                assignments = &(*assignments)->next;
            } else {
                *args = save_word(p);
                args = &(*args)->next;
            }
        } else if ((*redirects = redirect(p))) {
            redirects = &(*redirects)->next;
        } else {
            break;
        }
    }
    if (!cmd->simple.assignments && !cmd->simple.words && !cmd->redirects)
        syntax(p, nullptr);
}

/* A compound command suspends its parent's list until the matching
   terminator. Use an explicit stack for unbounded syntactic nesting. */
enum phase {
    PROGRAM, SUBSHELL, BRACES, IF_TEST, IF_BODY, ELSE_BODY,
    LOOP_TEST, LOOP_BODY, FOR_BODY, CASE_BODY
};

struct frame {
    struct frame *parent;
    struct sh_command *owner;
    enum phase phase;
    struct sh_and_or **list;
    struct sh_and_or *term;
    struct sh_pipeline *pipeline;
    struct sh_command *command;
    struct sh_branch *branch;
    struct sh_case_item *item;
};

static struct frame *push(struct parser *p, struct sh_command *owner)
{
    struct frame *f = malloc(sizeof *f);
    if (!f)
        fail(p, SH_PARSE_NOMEM);
    *f = (struct frame){.owner = owner, .parent = p->frame};
    p->frame = f;
    return f;
}

static void pop(struct parser *p)
{
    struct frame *old = p->frame;
    p->frame = old->parent;
    free(old);
}

static void begin_list(struct parser *p, enum phase phase, struct sh_and_or **list)
{
    struct frame *f = p->frame;
    f->phase = phase;
    f->list = list;
    f->term = nullptr;
    linebreak(p);
}

static void branch(struct parser *p, enum phase phase)
{
    struct frame *f = p->frame;
    struct sh_branch *b = node(p, sizeof *b);
    *b = (struct sh_branch){};
    if (f->branch)
        f->branch->next = b;
    else
        f->owner->branches = b;
    f->branch = b;
    begin_list(p, phase, phase == ELSE_BODY ? &b->body : &b->condition);
}

static void for_header(struct parser *p, struct sh_command *cmd)
{
    if (!name(p))
        syntax(p, nullptr);
    cmd->for_loop.name = save_word(p);
    bool newline = linebreak(p);
    if (keyword(p, "in")) {
        cmd->for_loop.explicit_in = true;
        struct sh_word **next = &cmd->for_loop.words;
        while (peek(p) == SH_TOKEN) {
            *next = save_word(p);
            next = &(*next)->next;
        }
        if (!accept(p, SH_SEMI) && peek(p) != SH_NEWLINE)
            syntax(p, nullptr);
        linebreak(p);
    } else if (!newline && accept(p, SH_SEMI)) {
        linebreak(p);
    }
    require_keyword(p, "do");
    begin_list(p, FOR_BODY, &cmd->for_loop.body);
}

/* Rule 4 recognizes esac only before the first unparenthesized pattern.
   Elsewhere in a pattern list even an unquoted reserved word is a WORD. */
static bool case_item(struct parser *p)
{
    linebreak(p);
    if (keyword(p, "esac"))
        return false;
    struct frame *f = p->frame;
    struct sh_case_item *item = node(p, sizeof *item);
    *item = (struct sh_case_item){};
    if (f->item)
        f->item->next = item;
    else
        f->owner->case_clause.items = item;
    f->item = item;
    accept(p, SH_LPAREN);
    struct sh_word **next = &item->patterns;
    do {
        *next = word(p);
        next = &(*next)->next;
    } while (accept(p, SH_PIPE));
    if (!accept(p, SH_RPAREN))
        syntax(p, ")");
    begin_list(p, CASE_BODY, &item->body);
    return true;
}

static bool compound_start(struct parser *p)
{
    return peek(p) == SH_LPAREN || at(p, "{") || at(p, "if") ||
           at(p, "while") || at(p, "until") || at(p, "for") || at(p, "case");
}

/* Return true when the command has opened a nested list. */
static bool compound(struct parser *p, struct sh_command *cmd)
{
    push(p, cmd);
    if (accept(p, SH_LPAREN)) {
        cmd->kind = SH_SUBSHELL;
        begin_list(p, SUBSHELL, &cmd->group);
    } else if (keyword(p, "{")) {
        cmd->kind = SH_BRACE_GROUP;
        begin_list(p, BRACES, &cmd->group);
    } else if (keyword(p, "if")) {
        cmd->kind = SH_IF;
        branch(p, IF_TEST);
    } else if (at(p, "while") || at(p, "until")) {
        cmd->kind = at(p, "while") ? SH_WHILE : SH_UNTIL;
        consume(p);
        branch(p, LOOP_TEST);
    } else if (keyword(p, "for")) {
        cmd->kind = SH_FOR;
        cmd->for_loop = (typeof(cmd->for_loop)){};
        for_header(p, cmd);
    } else if (keyword(p, "case")) {
        cmd->kind = SH_CASE;
        cmd->case_clause = (typeof(cmd->case_clause)){.subject = word(p)};
        linebreak(p);
        require_keyword(p, "in");
        if (!case_item(p)) {
            pop(p);
            redirect_list(p, cmd);
            return false;
        }
    } else {
        syntax(p, nullptr);
    }
    return true;
}

static bool ends_list(struct parser *p)
{
    if (peek(p) == EOF)
        return true;
    switch (p->frame->phase) {
    case PROGRAM:   return peek(p) == SH_NEWLINE;
    case SUBSHELL:  return peek(p) == SH_RPAREN;
    case BRACES:    return at(p, "}");
    case IF_TEST:   return at(p, "then");
    case IF_BODY:   return at(p, "elif") || at(p, "else") || at(p, "fi");
    case ELSE_BODY: return at(p, "fi");
    case LOOP_TEST: return at(p, "do");
    case LOOP_BODY:
    case FOR_BODY:  return at(p, "done");
    case CASE_BODY:
        return peek(p) == SH_DSEMI || peek(p) == SH_SEMI_AND || at(p, "esac");
    }
    abort();
}

/* Advance to another clause of this command, or return to its parent. */
static bool finish_list(struct parser *p)
{
    struct frame *f = p->frame;
    if (!f->term && f->phase != CASE_BODY)
        syntax(p, nullptr);
    switch (f->phase) {
    case PROGRAM:
        abort();
    case SUBSHELL:
        if (!accept(p, SH_RPAREN))
            syntax(p, ")");
        break;
    case BRACES:
        require_keyword(p, "}");
        break;
    case IF_TEST:
        require_keyword(p, "then");
        begin_list(p, IF_BODY, &f->branch->body);
        return false;
    case IF_BODY:
        if (keyword(p, "elif")) {
            branch(p, IF_TEST);
            return false;
        }
        if (keyword(p, "else")) {
            branch(p, ELSE_BODY);
            return false;
        }
        [[fallthrough]];
    case ELSE_BODY:
        require_keyword(p, "fi");
        break;
    case LOOP_TEST:
        require_keyword(p, "do");
        begin_list(p, LOOP_BODY, &f->branch->body);
        return false;
    case LOOP_BODY:
    case FOR_BODY:
        require_keyword(p, "done");
        break;
    case CASE_BODY:
        if (peek(p) == SH_SEMI_AND || peek(p) == SH_DSEMI) {
            f->item->fallthrough = peek(p) == SH_SEMI_AND;
            consume(p);
            if (case_item(p))
                return false;
        } else {
            require_keyword(p, "esac");
        }
        break;
    }
    struct sh_command *cmd = f->owner;
    pop(p);
    redirect_list(p, cmd);
    return true;
}

static void check_command_word(struct parser *p)
{
    if (peek(p) != SH_TOKEN || p->token.quoted)
        return;
    static const char *const closers[] = {
        "!", "}", "do", "done", "elif", "else", "esac", "fi", "in", "then"
    };
    for (size_t i = 0; i < countof(closers); ++i)
        if (at(p, closers[i]))
            syntax(p, nullptr);
}

static struct sh_command *new_command(struct parser *p)
{
    if (peek(p) == EOF)
        syntax(p, nullptr);
    struct sh_command *cmd = node(p, sizeof *cmd);
    *cmd = (struct sh_command){.line = p->token.line};
    return cmd;
}

/* Called at a reserved time. Each prefix has its own literal options. */
static struct sh_word *time_prefix(struct parser *p)
{
    struct sh_word *prefix = save_word(p);
    struct sh_word *last = prefix;
    if (at(p, "-p")) {
        last->next = save_word(p);
        last = last->next;
    }
    if (at(p, "--"))
        last->next = save_word(p);

    return prefix;
}

/* Give the outermost timer the stage's redirections so they cover every
   report. Redirections inside groups and function bodies stay there. */
static void finish_timing(struct sh_command *stage)
{
    struct sh_command *operand = stage->timed.operand;
    while (operand->kind == SH_TIME)
        operand = operand->timed.operand;
    stage->redirects = operand->redirects;
    operand->redirects = nullptr;
}

static bool command(struct parser *p)
{
    struct frame *f = p->frame;
    struct sh_command *cmd = new_command(p);
    if (f->command)
        f->command->next = cmd;
    else
        f->pipeline->commands = cmd;
    f->command = cmd;

    /* Parse "command : time command" iteratively. Only the outermost
       command links to the next pipeline stage. */
    while (at(p, "time")) {
        cmd->kind = SH_TIME;
        cmd->timed = (typeof(cmd->timed)){.words = time_prefix(p)};
        cmd->timed.operand = new_command(p);
        cmd = cmd->timed.operand;
    }
    if (compound_start(p))
        return compound(p, cmd);
    check_command_word(p);
    struct sh_word *first = name(p) ? save_word(p) : nullptr;
    if (first && accept(p, SH_LPAREN)) {
        if (!accept(p, SH_RPAREN))
            syntax(p, ")");
        linebreak(p);
        cmd->kind = SH_FUNCTION;
        cmd->function.name = first;
        cmd->function.body = new_command(p);
        return compound(p, cmd->function.body);
    }
    simple(p, cmd, first);
    return false;
}

static void pipeline(struct parser *p, enum sh_connector connector)
{
    struct frame *f = p->frame;
    struct sh_pipeline *pipe = node(p, sizeof *pipe);
    *pipe = (struct sh_pipeline){.connector = connector};
    if (f->pipeline)
        f->pipeline->next = pipe;
    else
        f->term->pipelines = pipe;
    f->pipeline = pipe;
    f->command = nullptr;
    if (keyword(p, "!"))
        pipe->negation = SH_NEGATE_PIPELINE;
}

static void and_or(struct parser *p)
{
    struct frame *f = p->frame;
    struct sh_and_or *term = node(p, sizeof *term);
    *term = (struct sh_and_or){};
    if (f->term)
        f->term->next = term;
    else
        *f->list = term;
    f->term = term;
    f->pipeline = nullptr;
    pipeline(p, SH_FIRST);
}

static void parse_list(struct parser *p)
{
    enum { TERM, COMMAND, AFTER_COMMAND } step = TERM;
    for (;;) {
        struct frame *f = p->frame;
        switch (step) {
        case TERM:
            if (ends_list(p)) {
                if (f->phase == PROGRAM) {
                    accept(p, SH_NEWLINE);
                    return;
                }
                if (finish_list(p))
                    step = AFTER_COMMAND;
                break;
            }
            and_or(p);
            step = COMMAND;
            break;
        case COMMAND:
            step = command(p) ? TERM : AFTER_COMMAND;
            break;
        case AFTER_COMMAND:
            if (f->command->kind == SH_TIME)
                finish_timing(f->command);
            if (accept(p, SH_PIPE)) {
                linebreak(p);
                step = COMMAND;
            } else if (peek(p) == SH_AND_IF || peek(p) == SH_OR_IF) {
                enum sh_connector op = peek(p) == SH_AND_IF ? SH_AND : SH_OR;
                consume(p);
                linebreak(p);
                pipeline(p, op);
                step = COMMAND;
            } else {
                if (accept(p, SH_AMP))
                    f->term->asynchronous = true;
                else if (!accept(p, SH_SEMI) && peek(p) != SH_NEWLINE && !ends_list(p))
                    syntax(p, nullptr);
                if (f->phase != PROGRAM)
                    linebreak(p);
                step = TERM;
            }
            break;
        }
    }
}

/* Keep all state that must survive a parse failure in the caller's frame. */
static enum sh_parse_result run(struct parser *p)
{
    if (setjmp(p->failure))
        return p->result;
    push(p, nullptr);
    begin_list(p, PROGRAM, &p->tree->list);
    parse_list(p);
    return p->tree->list ? SH_PARSE_OK : SH_PARSE_END;
}

enum sh_parse_result sh_parse(struct sh_lexer *lexer, struct sh_syntax *tree,
                              struct sh_parse_error *error)
{
    *tree = (struct sh_syntax){};
    *error = (struct sh_parse_error){};
    struct parser parser = {.lexer = lexer, .tree = tree, .error = error};
    enum sh_parse_result result = run(&parser);
    while (parser.frame)
        pop(&parser);
    free(parser.token.text);
    while (parser.saved) {
        struct sh_word *w = parser.saved;
        parser.saved = w->next;
        free(w->token.text);
        free(w);
    }
    if (result != SH_PARSE_OK)
        sh_syntax_destroy(tree);
    return result;
}
