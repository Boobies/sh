#include "parser.h"

#undef NDEBUG
#include <assert.h>
#include <stdcountof.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static locale_t startup;

static struct sh_syntax parse(const char *text)
{
    struct sh_input input = {.string = text};
    struct sh_lexer lexer = {.input = &input, .locale = startup};
    struct sh_syntax tree, rest;
    struct sh_parse_error error;
    assert(sh_parse(&lexer, &tree, &error) == SH_PARSE_OK);
    assert(sh_parse(&lexer, &rest, &error) == SH_PARSE_END);
    assert(!rest.list && !rest.storage);
    sh_input_destroy(&input);
    return tree;
}

static struct sh_command *first(struct sh_and_or *list)
{
    assert(list && list->pipelines && list->pipelines->commands);
    return list->pipelines->commands;
}

static void check_word(const struct sh_word *word, const char *text)
{
    assert(word && strcmp(word->token.text, text) == 0);
}

static void simple_commands(void)
{
    struct sh_syntax tree = parse("x='a b' 2>if y=1 run a <in z=2 {fd}>>log & >out; a-b=x");
    struct sh_command *cmd = first(tree.list);
    assert(cmd->kind == SH_SIMPLE && tree.list->asynchronous);
    check_word(cmd->simple.assignments, "x='a b'");
    check_word(cmd->simple.assignments->next, "y=1");
    assert(!cmd->simple.assignments->next->next);
    check_word(cmd->simple.words, "run");
    check_word(cmd->simple.words->next, "a");
    check_word(cmd->simple.words->next->next, "z=2");
    assert(!cmd->simple.words->next->next->next);

    struct sh_redirect *r = cmd->redirects;
    assert(r->op == SH_GREAT && r->source->token.kind == SH_IO_NUMBER);
    check_word(r->source, "2");
    check_word(r->target, "if");
    r = r->next;
    assert(r->op == SH_LESS && !r->source);
    check_word(r->target, "in");
    r = r->next;
    assert(r->op == SH_DGREAT && r->source->token.kind == SH_IO_LOCATION);
    check_word(r->source, "{fd}");
    check_word(r->target, "log");
    assert(!r->next);
    cmd = first(tree.list->next);
    assert(!cmd->simple.words && !cmd->simple.assignments);
    check_word(cmd->redirects->target, "out");
    cmd = first(tree.list->next->next);
    check_word(cmd->simple.words, "a-b=x");
    assert(!cmd->simple.assignments);
    sh_syntax_destroy(&tree);
}

static void redirection_locations(void)
{
    struct sh_syntax tree = parse("{_log2}>>out cmd {f\\\nd}<&0 {if}>&-; "
                                  "cat {doc}<<E\nbody\nE\n");
    struct sh_redirect *r = first(tree.list)->redirects;
    check_word(r->source, "{_log2}");
    check_word(r->next->source, "{fd}");
    check_word(r->next->next->source, "{if}");
    r = first(tree.list->next)->redirects;
    check_word(r->source, "{doc}");
    assert(strcmp(r->body, "body\n") == 0);
    sh_syntax_destroy(&tree);

    /* The operand of a duplication may still change at expansion time. */
    tree = parse("cmd '{a-b}' >out {fd} >&bad {}<in {dup}<&\"$source\"");
    struct sh_command *cmd = first(tree.list);
    check_word(cmd->simple.words->next, "'{a-b}'");
    check_word(cmd->simple.words->next->next, "{fd}");
    check_word(cmd->simple.words->next->next->next, "{}");
    check_word(cmd->redirects->next->target, "bad");
    check_word(cmd->redirects->next->next->next->target, "\"$source\"");
    sh_syntax_destroy(&tree);
}

static void reserved_words(void)
{
    struct sh_syntax tree = parse("[[; ]]; function; namespace; select; 'time'; "
                                  "echo time; x=y if; >file done; \\if");
    const char *names[] = {
        "[[", "]]", "function", "namespace", "select", "'time'",
        "echo", "if", "done", "\\if"
    };
    struct sh_and_or *term = tree.list;
    for (size_t i = 0; i < countof(names); ++i) {
        struct sh_command *cmd = first(term);
        assert(cmd->kind == SH_SIMPLE);
        check_word(cmd->simple.words, names[i]);
        if (i == 6)
            check_word(cmd->simple.words->next, "time");
        term = term->next;
    }
    assert(!term);
    sh_syntax_destroy(&tree);

    tree = parse("label: arg; x=value: cmd; a-b=x:; :");
    check_word(first(tree.list)->simple.words, "label:");
    struct sh_command *cmd = first(tree.list->next);
    check_word(cmd->simple.assignments, "x=value:");
    check_word(cmd->simple.words, "cmd");
    check_word(first(tree.list->next->next)->simple.words, "a-b=x:");
    check_word(first(tree.list->next->next->next)->simple.words, ":");
    sh_syntax_destroy(&tree);
}

static void precedence(void)
{
    struct sh_syntax tree = parse("\n! a | # comment\n b &&\nc || ! (d; e) & f;");
    struct sh_pipeline *p = tree.list->pipelines;
    assert(p->negation == SH_NEGATE_PIPELINE && p->connector == SH_FIRST);
    check_word(p->commands->simple.words, "a");
    check_word(p->commands->next->simple.words, "b");
    assert(p->commands->next->line == 3 && !p->commands->next->next);
    p = p->next;
    assert(p->negation == SH_NOT_NEGATED && p->connector == SH_AND);
    check_word(p->commands->simple.words, "c");
    p = p->next;
    assert(p->negation == SH_NEGATE_PIPELINE && p->connector == SH_OR && !p->next);
    assert(p->commands->kind == SH_SUBSHELL);
    check_word(first(p->commands->group)->simple.words, "d");
    check_word(first(p->commands->group->next)->simple.words, "e");
    assert(tree.list->asynchronous && !tree.list->next->asynchronous);
    check_word(first(tree.list->next)->simple.words, "f");
    sh_syntax_destroy(&tree);

    tree = parse("!(a | b) && !(c)");
    p = tree.list->pipelines;
    assert(p->negation == SH_NEGATE_PIPELINE && p->commands->kind == SH_SUBSHELL);
    check_word(first(p->commands->group)->next->simple.words, "b");
    assert(p->next->negation == SH_NEGATE_PIPELINE && p->next->commands->kind == SH_SUBSHELL);
    sh_syntax_destroy(&tree);
}

static struct sh_command *timed_operand(struct sh_command *timer)
{
    assert(timer && timer->kind == SH_TIME);
    check_word(timer->timed.words, "time");
    assert(timer->timed.operand && !timer->timed.operand->next);
    return timer->timed.operand;
}

static void timed_commands(void)
{
    struct sh_syntax tree = parse("time a | b && a |\n time -p -- b | c || d | time e");
    struct sh_pipeline *p = tree.list->pipelines;
    assert(p->negation == SH_NOT_NEGATED);
    check_word(timed_operand(p->commands)->simple.words, "a");
    assert(p->commands->next->kind == SH_SIMPLE);
    check_word(p->commands->next->simple.words, "b");

    p = p->next;
    assert(p->connector == SH_AND && p->commands->kind == SH_SIMPLE);
    struct sh_command *timer = p->commands->next;
    struct sh_command *cmd = timed_operand(timer);
    check_word(timer->timed.words->next, "-p");
    check_word(timer->timed.words->next->next, "--");
    assert(!timer->timed.words->next->next->next && timer->line == 2);
    check_word(cmd->simple.words, "b");
    assert(timer->next->kind == SH_SIMPLE);
    check_word(timer->next->simple.words, "c");

    p = p->next;
    assert(p->connector == SH_OR && p->commands->kind == SH_SIMPLE);
    check_word(timed_operand(p->commands->next)->simple.words, "e");
    sh_syntax_destroy(&tree);

    tree = parse("time -p utility arg; 'time' a | \\time b | \"time\" c");
    timer = first(tree.list);
    cmd = timed_operand(timer);
    check_word(timer->timed.words->next, "-p");
    check_word(cmd->simple.words, "utility");
    check_word(cmd->simple.words->next, "arg");
    cmd = first(tree.list->next);
    assert(cmd->kind == SH_SIMPLE && cmd->next->kind == SH_SIMPLE);
    assert(cmd->next->next->kind == SH_SIMPLE);
    check_word(cmd->simple.words, "'time'");
    check_word(cmd->next->simple.words, "\\time");
    check_word(cmd->next->next->simple.words, "\"time\"");
    sh_syntax_destroy(&tree);
}

static void timed_compounds(void)
{
    struct sh_syntax tree = parse("time -p (a | b) | c; a | time -- { b | c; } | d");
    struct sh_command *timer = first(tree.list);
    struct sh_command *cmd = timed_operand(timer);
    check_word(timer->timed.words->next, "-p");
    assert(cmd->kind == SH_SUBSHELL && timer->next->kind == SH_SIMPLE);
    check_word(first(cmd->group)->next->simple.words, "b");
    check_word(timer->next->simple.words, "c");
    timer = first(tree.list->next)->next;
    cmd = timed_operand(timer);
    check_word(timer->timed.words->next, "--");
    assert(cmd->kind == SH_BRACE_GROUP && timer->next->kind == SH_SIMPLE);
    check_word(first(cmd->group)->next->simple.words, "c");
    check_word(timer->next->simple.words, "d");
    sh_syntax_destroy(&tree);

    tree = parse("time while a; do b; done | time if c; then d; fi | e");
    timer = first(tree.list);
    cmd = timed_operand(timer);
    assert(cmd->kind == SH_WHILE && first(cmd->branches->body)->kind == SH_SIMPLE);
    cmd = timed_operand(timer->next);
    assert(cmd->kind == SH_IF && first(cmd->branches->condition)->kind == SH_SIMPLE);
    assert(timer->next->next->kind == SH_SIMPLE);
    sh_syntax_destroy(&tree);
}

static void timing_and_negation(void)
{
    struct sh_syntax tree = parse("! time foo | bar && time (! foo | bar) || next");
    struct sh_pipeline *p = tree.list->pipelines;
    assert(p->negation == SH_NEGATE_PIPELINE);
    check_word(timed_operand(p->commands)->simple.words, "foo");
    assert(p->commands->next->kind == SH_SIMPLE);
    check_word(p->commands->next->simple.words, "bar");

    p = p->next;
    assert(p->negation == SH_NOT_NEGATED && p->connector == SH_AND);
    struct sh_command *group = timed_operand(p->commands);
    assert(group->kind == SH_SUBSHELL && !p->commands->next);
    struct sh_pipeline *inner = group->group->pipelines;
    assert(inner->negation == SH_NEGATE_PIPELINE);
    check_word(inner->commands->simple.words, "foo");
    check_word(inner->commands->next->simple.words, "bar");
    p = p->next;
    assert(p->connector == SH_OR && p->negation == SH_NOT_NEGATED);
    assert(p->commands->kind == SH_SIMPLE);
    sh_syntax_destroy(&tree);

    tree = parse("a | time -p { ! b | c; } | d");
    p = tree.list->pipelines;
    assert(p->negation == SH_NOT_NEGATED && p->commands->kind == SH_SIMPLE);
    struct sh_command *timer = p->commands->next;
    group = timed_operand(timer);
    check_word(timer->timed.words->next, "-p");
    assert(group->kind == SH_BRACE_GROUP && timer->next->kind == SH_SIMPLE);
    inner = group->group->pipelines;
    assert(inner->negation == SH_NEGATE_PIPELINE);
    check_word(inner->commands->simple.words, "b");
    check_word(inner->commands->next->simple.words, "c");
    check_word(timer->next->simple.words, "d");
    sh_syntax_destroy(&tree);
}

static void timed_redirections(void)
{
    struct sh_syntax tree = parse("time cmd 2>log; time 2>errors cmd 1>&2");
    struct sh_command *timer = first(tree.list);
    struct sh_command *cmd = timed_operand(timer);
    check_word(cmd->simple.words, "cmd");
    assert(!cmd->redirects && !timer->redirects->next);
    check_word(timer->redirects->source, "2");
    check_word(timer->redirects->target, "log");

    timer = first(tree.list->next);
    cmd = timed_operand(timer);
    assert(!cmd->redirects);
    check_word(cmd->simple.words, "cmd");
    struct sh_redirect *r = timer->redirects;
    check_word(r->target, "errors");
    assert(r->next->op == SH_GREATAND);
    check_word(r->next->source, "1");
    check_word(r->next->target, "2");
    sh_syntax_destroy(&tree);

    tree = parse("time { cmd 2>inner; } 2>outer | sink 2>other");
    timer = first(tree.list);
    cmd = timed_operand(timer);
    assert(cmd->kind == SH_BRACE_GROUP && !cmd->redirects);
    check_word(timer->redirects->target, "outer");
    check_word(first(cmd->group)->redirects->target, "inner");
    check_word(timer->next->redirects->target, "other");
    sh_syntax_destroy(&tree);
}

static void nested_timing(void)
{
    struct sh_syntax tree = parse("time time cmd; a | time -p time -- (b | c) 2>log | d;"
                                  " time 'time' cmd");
    struct sh_command *outer = first(tree.list);
    struct sh_command *inner = timed_operand(outer);
    check_word(timed_operand(inner)->simple.words, "cmd");
    assert(!outer->timed.words->next && !inner->timed.words->next);

    outer = first(tree.list->next)->next;
    inner = timed_operand(outer);
    struct sh_command *cmd = timed_operand(inner);
    check_word(outer->timed.words->next, "-p");
    check_word(inner->timed.words->next, "--");
    check_word(outer->redirects->target, "log");
    assert(!inner->redirects && !cmd->redirects && cmd->kind == SH_SUBSHELL);
    check_word(first(cmd->group)->next->simple.words, "c");
    check_word(outer->next->simple.words, "d");

    cmd = timed_operand(first(tree.list->next->next));
    assert(cmd->kind == SH_SIMPLE);
    check_word(cmd->simple.words, "'time'");
    check_word(cmd->simple.words->next, "cmd");
    sh_syntax_destroy(&tree);
}

static void conditionals(void)
{
    struct sh_syntax tree = parse("if a; then\nwhile b; do c; done\n"
                                  "elif d; then until e; do f; done\nelse g; fi >out");
    struct sh_command *cmd = first(tree.list);
    assert(cmd->kind == SH_IF);
    check_word(cmd->redirects->target, "out");
    struct sh_branch *branch = cmd->branches;
    check_word(first(branch->condition)->simple.words, "a");
    assert(first(branch->body)->kind == SH_WHILE);
    check_word(first(first(branch->body)->branches->condition)->simple.words, "b");
    check_word(first(first(branch->body)->branches->body)->simple.words, "c");
    branch = branch->next;
    check_word(first(branch->condition)->simple.words, "d");
    assert(first(branch->body)->kind == SH_UNTIL);
    branch = branch->next;
    assert(!branch->condition && !branch->next);
    check_word(first(branch->body)->simple.words, "g");
    sh_syntax_destroy(&tree);
}

static void loops(void)
{
    struct sh_syntax tree = parse("for i do a; done; for j in; do b; done; "
                                  "for in\nin if done 'x y'\ndo c; done");
    struct sh_command *cmd = first(tree.list);
    assert(cmd->kind == SH_FOR && !cmd->for_loop.explicit_in);
    check_word(cmd->for_loop.name, "i");
    cmd = first(tree.list->next);
    assert(cmd->for_loop.explicit_in && !cmd->for_loop.words);
    cmd = first(tree.list->next->next);
    check_word(cmd->for_loop.name, "in");
    check_word(cmd->for_loop.words, "if");
    check_word(cmd->for_loop.words->next, "done");
    check_word(cmd->for_loop.words->next->next, "'x y'");
    check_word(first(cmd->for_loop.body)->simple.words, "c");
    sh_syntax_destroy(&tree);
}

static void cases(void)
{
    struct sh_syntax tree = parse("case in in\n(esac|if) a ;&\nb|esac) ;; 'esac') c\nesac;"
                                  " case x in esac");
    struct sh_command *cmd = first(tree.list);
    assert(cmd->kind == SH_CASE);
    check_word(cmd->case_clause.subject, "in");
    struct sh_case_item *item = cmd->case_clause.items;
    check_word(item->patterns, "esac");
    check_word(item->patterns->next, "if");
    check_word(first(item->body)->simple.words, "a");
    assert(item->fallthrough);
    item = item->next;
    check_word(item->patterns->next, "esac");
    assert(!item->body && !item->fallthrough);
    item = item->next;
    check_word(item->patterns, "'esac'");
    assert(!item->next);
    assert(!first(tree.list->next)->case_clause.items);
    sh_syntax_destroy(&tree);
}

static void functions(void)
{
    struct sh_syntax tree = parse("f ()\n{ a=$1; echo \"$a\"; } 2>\"$log\" | sink");
    struct sh_command *f = first(tree.list);
    assert(f->kind == SH_FUNCTION && !f->redirects);
    check_word(f->function.name, "f");
    struct sh_command *body = f->function.body;
    assert(body->kind == SH_BRACE_GROUP);
    check_word(body->redirects->target, "\"$log\"");
    check_word(first(body->group)->simple.assignments, "a=$1");
    check_word(first(body->group->next)->simple.words->next, "\"$a\"");
    check_word(f->next->simple.words, "sink");
    sh_syntax_destroy(&tree);
}

static void here_documents(void)
{
    struct sh_syntax tree = parse("cat 3<<one <<-E\"N\"'D' arg | # wait\n"
                                  "one \n$var $(unclosed\none\n"
                                  "\t\tvalue\\\n\tline\n\tEND\n"
                                  "sink <<\\last\n# text\nlast");
    struct sh_command *cmd = first(tree.list);
    check_word(cmd->simple.words->next, "arg");
    struct sh_redirect *r = cmd->redirects;
    check_word(r->source, "3");
    assert(r->op == SH_DLESS && !r->target->token.quoted);
    assert(strcmp(r->body, "one \n$var $(unclosed\n") == 0);
    r = r->next;
    check_word(r->target, "E\"N\"'D'");
    assert(r->op == SH_DLESSDASH && r->target->token.quoted);
    assert(strcmp(r->body, "value\\\nline\n") == 0);
    assert(!r->next);
    cmd = cmd->next;
    assert(cmd->line == 8);
    check_word(cmd->simple.words, "sink");
    assert(cmd->redirects->target->token.quoted);
    assert(strcmp(cmd->redirects->body, "# text\n") == 0);
    sh_syntax_destroy(&tree);

    tree = parse("if a <<-end; then b <<''; fi\n"
                 "\tfoo\\\n\tbar\n \tx\n\\\\\n\tend\n\n");
    struct sh_branch *branch = first(tree.list)->branches;
    r = first(branch->condition)->redirects;
    assert(strcmp(r->body, "foo\tbar\n \tx\n\\\\\n") == 0);
    r = first(branch->body)->redirects;
    assert(r->target->token.quoted && strcmp(r->body, "") == 0);
    sh_syntax_destroy(&tree);

    tree = parse("cat <<A 'one\nA\ntwo' <<B |\nfirst\nA\nsecond\nB\nsink\n");
    cmd = first(tree.list);
    check_word(cmd->simple.words->next, "'one\nA\ntwo'");
    assert(cmd->simple.words->next->token.line == 1);
    assert(cmd->redirects->next->target->token.line == 3);
    assert(strcmp(cmd->redirects->body, "first\n") == 0);
    assert(strcmp(cmd->redirects->next->body, "second\n") == 0);
    assert(cmd->next->line == 8);
    sh_syntax_destroy(&tree);

    tree = parse("cat <<EOF <<-END <<'END'\n"
                 "a\\\nEOF\nEO\\\nF\n"
                 "\tx\n\tE\\\nND\n"
                 "E\\\nND\nEND\n");
    r = first(tree.list)->redirects;
    assert(strcmp(r->body, "aEOF\n") == 0);
    assert(strcmp(r->next->body, "x\n") == 0);
    assert(strcmp(r->next->next->body, "E\\\nND\n") == 0);
    sh_syntax_destroy(&tree);

    tree = parse("cat <<$end <<\"$end\" <<~/*\n"
                 "a\\\nb\n$end\na\\\nb\n$end\nx\n~/*\n");
    r = first(tree.list)->redirects;
    assert(!r->target->token.quoted && strcmp(r->body, "ab\n") == 0);
    r = r->next;
    assert(r->target->token.quoted && strcmp(r->body, "a\\\nb\n") == 0);
    assert(strcmp(r->next->body, "x\n") == 0);
    sh_syntax_destroy(&tree);

    tree = parse("cat <<$(echo x) <<$((1+2))\n"
                 "x\n$(echo x)\n3\n$((1+2))\n");
    r = first(tree.list)->redirects;
    assert(strcmp(r->body, "x\n") == 0);
    assert(strcmp(r->next->body, "3\n") == 0);
    sh_syntax_destroy(&tree);

    tree = parse("cat <<E$'\\x4e\\104\\t\\''\nraw\\\nEND\t'\n");
    r = first(tree.list)->redirects;
    assert(r->target->token.quoted && strcmp(r->body, "raw\\\n") == 0);
    sh_syntax_destroy(&tree);

    tree = parse("cat <<$'\\e\\cI\\ci\\c\\\\\\c?'\ntext\n\033\t\t\034\177\n");
    assert(strcmp(first(tree.list)->redirects->body, "text\n") == 0);
    sh_syntax_destroy(&tree);

    tree = parse("cat <<\"a\\b\\\"c\" &&\nx\na\\b\"c\nnext");
    assert(strcmp(first(tree.list)->redirects->body, "x\n") == 0);
    check_word(tree.list->pipelines->next->commands->simple.words, "next");
    sh_syntax_destroy(&tree);
}

static void here_document_locale(void)
{
    locale_t gbk = newlocale(LC_CTYPE_MASK, "zh_CN.gbk", (locale_t)0);
    if (!gbk)
        return;
    locale_t before = uselocale((locale_t)0);
    struct sh_input input = {.string = "cat <<E <<\"\x81\x5c\" <<$'\\x81\\x5c\\cI'\n"
                                       "\x81\x5c\nE\nx\n\x81\x5c\ny\n\x81\x5c\t\n"};
    struct sh_lexer lexer = {.input = &input, .locale = gbk};
    struct sh_syntax tree;
    struct sh_parse_error error;
    assert(sh_parse(&lexer, &tree, &error) == SH_PARSE_OK);
    struct sh_redirect *r = first(tree.list)->redirects;
    assert(strcmp(r->body, "\x81\x5c\n") == 0);
    assert(strcmp(r->next->body, "x\n") == 0);
    assert(strcmp(r->next->next->body, "y\n") == 0);
    assert(uselocale((locale_t)0) == before);
    sh_syntax_destroy(&tree);
    sh_input_destroy(&input);
    freelocale(gbk);
}

static void dollar_single_quotes(void)
{
    /* Ordinary command words stay unexpanded, including on skipped paths. */
    struct sh_syntax tree = parse("false && cmd $'\\q' $'\\400'\n");
    struct sh_word *words = tree.list->pipelines->next->commands->simple.words;
    check_word(words->next, "$'\\q'");
    check_word(words->next->next, "$'\\400'");
    sh_syntax_destroy(&tree);

    /* The delimiter must be known to read the body, even on a skipped path. */
    tree = parse("false && cat <<$'\\x417' <<X$'\\1017\\0ignored'Y <<$'\\x00'\n"
                 "first\nA7\nsecond\nXA7Y\nthird\n\n");
    struct sh_redirect *r = tree.list->pipelines->next->commands->redirects;
    assert(strcmp(r->body, "first\n") == 0);
    assert(strcmp(r->next->body, "second\n") == 0);
    assert(strcmp(r->next->next->body, "third\n") == 0);
    sh_syntax_destroy(&tree);

    struct sh_input input = {.string = "cat <<E <<$'\\q'\nfirst\nE\nsecond\n"};
    struct sh_lexer lexer = {.input = &input, .locale = startup};
    struct sh_parse_error error;
    assert(sh_parse(&lexer, &tree, &error) == SH_PARSE_EXPANSION_ERROR);
    assert(error.lexical == SH_LEX_ESCAPE_UNKNOWN && error.line == 1);
    assert(input.number == 3 && strcmp(input.string, "second\n") == 0);
    assert(!tree.list && !tree.storage);
    sh_input_destroy(&input);

    input = (struct sh_input){.string = "cat <<$'END\\0\\400'\nbody\nEND\n"};
    lexer = (struct sh_lexer){.input = &input, .locale = startup};
    assert(sh_parse(&lexer, &tree, &error) == SH_PARSE_EXPANSION_ERROR);
    assert(error.lexical == SH_LEX_ESCAPE_RANGE && error.line == 1);
    assert(!tree.list && !tree.storage);
    sh_input_destroy(&input);
}

static void missing_delimiters(void)
{
    struct sh_syntax tree = parse("cat <<A <<B arg\nfirst\nA\nsecond\n");
    struct sh_redirect *r = first(tree.list)->redirects;
    assert(r->error == SH_REDIRECT_OK && strcmp(r->body, "first\n") == 0);
    assert(r->next->error == SH_REDIRECT_MISSING_DELIMITER && !r->next->body);
    assert(tree.missing_delimiter_line == 1);
    check_word(r->next->target, "B");
    check_word(first(tree.list)->simple.words->next, "arg");
    sh_syntax_destroy(&tree);

    tree = parse("cat <<A arg; : <<B");
    assert(first(tree.list)->redirects->error == SH_REDIRECT_MISSING_DELIMITER);
    check_word(first(tree.list)->simple.words->next, "arg");
    assert(first(tree.list->next)->redirects->error == SH_REDIRECT_MISSING_DELIMITER);
    sh_syntax_destroy(&tree);
    assert(!tree.missing_delimiter_line);

    tree = parse("\nfalse && (cat <<A 'arg\nnext' <<B)\nbody\n");
    assert(tree.missing_delimiter_line == 2);
    sh_syntax_destroy(&tree);

    /* Unlike a command_string, a stream needs a real terminating newline. */
    FILE *stream = tmpfile();
    assert(stream && fputs("cat <<end\ntext\nend", stream) >= 0);
    rewind(stream);
    struct sh_input input = {.stream = stream};
    struct sh_lexer lexer = {.input = &input, .locale = startup};
    struct sh_parse_error error;
    assert(sh_parse(&lexer, &tree, &error) == SH_PARSE_OK);
    r = first(tree.list)->redirects;
    assert(r->error == SH_REDIRECT_MISSING_DELIMITER && !r->body);
    sh_syntax_destroy(&tree);
    sh_input_destroy(&input);
    assert(fclose(stream) == 0);
}

static void here_document_errors(void)
{
    /* A grammar error in a saved token is diagnosed on its original line
       after reading the body. The next command is still untouched. */
    struct sh_input input = {.string = "cat <<E ; ; other\ntext\nE\nnext\n"};
    struct sh_lexer lexer = {.input = &input, .locale = startup};
    struct sh_syntax tree;
    struct sh_parse_error error;
    assert(sh_parse(&lexer, &tree, &error) == SH_PARSE_SYNTAX);
    assert(error.line == 1 && input.number == 3 && !tree.storage);
    assert(strcmp(input.string, "next\n") == 0);
    sh_input_destroy(&input);

    /* Errors in the body are input errors, even with a quoted delimiter. */
    FILE *stream = tmpfile();
    assert(stream);
    const char script[] = "cat <<a <<'b' arg\nfirst\na\nsecond\0line\nb\n";
    assert(fwrite(script, 1, sizeof script - 1, stream) == sizeof script - 1);
    rewind(stream);
    input = (struct sh_input){.stream = stream};
    lexer = (struct sh_lexer){.input = &input, .locale = startup};
    assert(sh_parse(&lexer, &tree, &error) == SH_PARSE_LEX_ERROR);
    assert(error.line == 4 && error.lexical == SH_LEX_NUL_BYTE);
    assert(!tree.list && !tree.storage);
    sh_input_destroy(&input);
    assert(fclose(stream) == 0);
}

static void incremental(void)
{
    struct sh_input input = {.string = "\n# comment\none; two\nthree\n'bad"};
    struct sh_lexer lexer = {.input = &input, .locale = startup};
    struct sh_syntax tree;
    struct sh_parse_error error;
    assert(sh_parse(&lexer, &tree, &error) == SH_PARSE_OK);
    assert(input.number == 3 && tree.list->next);
    sh_syntax_destroy(&tree);
    assert(sh_parse(&lexer, &tree, &error) == SH_PARSE_OK);
    assert(input.number == 4 && !tree.list->next);
    sh_syntax_destroy(&tree);
    assert(sh_parse(&lexer, &tree, &error) == SH_PARSE_LEX_ERROR);
    assert(error.line == 5 && error.lexical == SH_LEX_SINGLE_QUOTE);
    assert(!tree.storage && !tree.list);
    sh_input_destroy(&input);

    int fds[2];
    assert(pipe(fds) == 0);
    FILE *stream = fdopen(fds[0], "r");
    assert(stream && sh_prepare_stdin(stream) == 0);
    const char script[] = "if a <<end; then\ntest\nend\nread x\nfi\nvalue\nb";
    assert(write(fds[1], script, sizeof script - 1) == sizeof script - 1);
    assert(close(fds[1]) == 0);
    input = (struct sh_input){.stream = stream};
    lexer = (struct sh_lexer){.input = &input, .locale = startup};
    assert(sh_parse(&lexer, &tree, &error) == SH_PARSE_OK);
    assert(input.number == 5);
    struct sh_branch *branch = first(tree.list)->branches;
    assert(strcmp(first(branch->condition)->redirects->body, "test\n") == 0);
    sh_syntax_destroy(&tree);
    char value[6];
    assert(read(fds[0], value, sizeof value) == sizeof value);
    assert(memcmp(value, "value\n", sizeof value) == 0);
    assert(sh_parse(&lexer, &tree, &error) == SH_PARSE_OK);
    check_word(first(tree.list)->simple.words, "b");
    sh_syntax_destroy(&tree);
    sh_input_destroy(&input);
    assert(fclose(stream) == 0);
}

static void invalid(void)
{
    const char *scripts[] = {
        "a |", "&& a", "a &&\n", "a; ;", "a & ;", "! ! a", "a | ! b",
        "time", "time;", "time\n", "time || fallback", "time && a", "time | b",
        "a | time", "time -p", "time -p --;", "time time", "time time || fallback",
        "time ! foo | bar", "a | time ! b | c", "time -p !(cmd)",
        "{9fd}>out", "cmd {bad-name}<in", "false && cmd {a.b}>out",
        "cmd {'fd'}>out", "cmd {f\"d\"}>&-", "cmd {f\\d}<&0",
        "cmd {$name}>out", "cmd {a=b}>>log", "(cmd) {1}<>file",
        "{ cmd; } {a:b}>out", "cmd {bad-name}<<E\nE\n",
        "a 2>", "> ;", "a > | b", "()", "{ ; }", "(a", "a )", "{ a }",
        "if a; then fi", "if a; b; fi", "if a; then b", "else", "done",
        "while a; done", "until a; do done", "for 1 in x; do a; done",
        "for i in a do b; done", "case x in a|) ;; esac", "case x in a) b;;",
        "f() echo a", "f(x) { a; }", "a-b() (cmd)", "(a) b"
    };
    for (size_t i = 0; i < countof(scripts); ++i) {
        struct sh_input input = {.string = scripts[i]};
        struct sh_lexer lexer = {.input = &input, .locale = startup};
        struct sh_syntax tree;
        struct sh_parse_error error;
        assert(sh_parse(&lexer, &tree, &error) == SH_PARSE_SYNTAX);
        assert(!tree.list && !tree.storage && error.line);
        sh_input_destroy(&input);
    }

    struct sh_input input = {.string = "if a; then\n b\n"};
    struct sh_lexer lexer = {.input = &input, .locale = startup};
    struct sh_syntax tree;
    struct sh_parse_error error;
    assert(sh_parse(&lexer, &tree, &error) == SH_PARSE_SYNTAX);
    assert(error.line == 2 && error.expected && strcmp(error.expected, "fi") == 0);
    sh_input_destroy(&input);
}

static void deeply_nested(void)
{
    const size_t depth = 8192;
    char *text = malloc(5 * depth + 2);
    assert(text);
    for (size_t i = 0; i < depth; ++i)
        memcpy(text + 2 * i, "( ", 2);
    text[2 * depth] = 'a';
    memset(text + 2 * depth + 1, ')', depth);
    text[3 * depth + 1] = '\0';
    struct sh_syntax tree = parse(text);
    struct sh_command *cmd = first(tree.list);
    for (size_t i = 0; i < depth; ++i) {
        assert(cmd->kind == SH_SUBSHELL);
        cmd = first(cmd->group);
    }
    check_word(cmd->simple.words, "a");
    sh_syntax_destroy(&tree);

    /* A failure with the entire stack still live must also unwind safely. */
    text[2 * depth + 1] = '\0';
    struct sh_input input = {.string = text};
    struct sh_lexer lexer = {.input = &input, .locale = startup};
    struct sh_parse_error error;
    assert(sh_parse(&lexer, &tree, &error) == SH_PARSE_SYNTAX);
    assert(!tree.storage && !tree.list && error.expected && !strcmp(error.expected, ")"));
    sh_input_destroy(&input);

    for (size_t i = 0; i < depth; ++i)
        memcpy(text + 5 * i, "time ", 5);
    memcpy(text + 5 * depth, "a", 2);
    tree = parse(text);
    cmd = first(tree.list);
    for (size_t i = 0; i < depth; ++i)
        cmd = timed_operand(cmd);
    assert(cmd->kind == SH_SIMPLE);
    check_word(cmd->simple.words, "a");
    sh_syntax_destroy(&tree);
    free(text);
}

int main(void)
{
    startup = duplocale(uselocale((locale_t)0));
    assert(startup);
    simple_commands();
    redirection_locations();
    reserved_words();
    precedence();
    timed_commands();
    timed_compounds();
    timing_and_negation();
    timed_redirections();
    nested_timing();
    conditionals();
    loops();
    cases();
    functions();
    here_documents();
    here_document_locale();
    dollar_single_quotes();
    missing_delimiters();
    here_document_errors();
    incremental();
    invalid();
    deeply_nested();
    freelocale(startup);
}
