#include "lexer.h"

#undef NDEBUG
#include <assert.h>
#include <stdcountof.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <wctype.h>

static locale_t startup;

struct expected {
    enum sh_token_kind kind;
    const char *text;
    size_t line;
};

static void check(struct sh_lexer *lexer, const struct expected expected[])
{
    struct sh_token token;
    for (size_t i = 0; expected[i].text; ++i) {
        assert(sh_lex(lexer, &token) == SH_LEX_OK);
        assert(token.kind == expected[i].kind);
        assert(strcmp(token.text, expected[i].text) == 0);
        assert(token.line == expected[i].line);
        free(token.text);
    }
}

static void check_string(const char *script, const struct expected expected[])
{
    struct sh_input input = {.string = script};
    struct sh_lexer lexer = {.input = &input, .locale = startup};
    check(&lexer, expected);
    struct sh_token token;
    assert(sh_lex(&lexer, &token) == SH_LEX_END);
    sh_input_destroy(&input);
}

static void operators(void)
{
    check_string("& ( ) ; | && || ;; ;&\n< > << >> <& >& <> <<- >|",
        (struct expected[]){
            {SH_AMP, "&", 1}, {SH_LPAREN, "(", 1}, {SH_RPAREN, ")", 1},
            {SH_SEMI, ";", 1}, {SH_PIPE, "|", 1},
            {SH_AND_IF, "&&", 1}, {SH_OR_IF, "||", 1},
            {SH_DSEMI, ";;", 1}, {SH_SEMI_AND, ";&", 1}, {SH_NEWLINE, "\n", 1},
            {SH_LESS, "<", 2}, {SH_GREAT, ">", 2},
            {SH_DLESS, "<<", 2}, {SH_DGREAT, ">>", 2},
            {SH_LESSAND, "<&", 2}, {SH_GREATAND, ">&", 2},
            {SH_LESSGREAT, "<>", 2}, {SH_DLESSDASH, "<<-", 2},
            {SH_CLOBBER, ">|", 2}, {}
        });
    check_string("x&&y||z;foo|bar;&(abc)", (struct expected[]){
        {SH_TOKEN, "x", 1}, {SH_AND_IF, "&&", 1},
        {SH_TOKEN, "y", 1}, {SH_OR_IF, "||", 1},
        {SH_TOKEN, "z", 1}, {SH_SEMI, ";", 1},
        {SH_TOKEN, "foo", 1}, {SH_PIPE, "|", 1},
        {SH_TOKEN, "bar", 1}, {SH_SEMI_AND, ";&", 1},
        {SH_LPAREN, "(", 1}, {SH_TOKEN, "abc", 1}, {SH_RPAREN, ")", 1}, {}
    });
}

static void boundaries(void)
{
    check_string("", (struct expected[]){{}});
    check_string(" \t# comment\\\nword#suffix;#another\n\n#last",
        (struct expected[]){
            {SH_NEWLINE, "\n", 1}, {SH_TOKEN, "word#suffix", 2},
            {SH_SEMI, ";", 2}, {SH_NEWLINE, "\n", 2}, {SH_NEWLINE, "\n", 3}, {}
        });
    check_string("\\\nx\\\ny&\\\n& 1\\\n2\\\n>f <\\\n<\\\n-EOF",
        (struct expected[]){
            {SH_TOKEN, "xy", 2}, {SH_AND_IF, "&&", 3},
            {SH_IO_NUMBER, "12", 4}, {SH_GREAT, ">", 6}, {SH_TOKEN, "f", 6},
            {SH_DLESSDASH, "<<-", 6}, {SH_TOKEN, "EOF", 8}, {}
        });
    check_string("2>a 2 >b \\2>c 2\\>d '2'<e 01<&0", (struct expected[]){
        {SH_IO_NUMBER, "2", 1}, {SH_GREAT, ">", 1}, {SH_TOKEN, "a", 1},
        {SH_TOKEN, "2", 1}, {SH_GREAT, ">", 1}, {SH_TOKEN, "b", 1},
        {SH_TOKEN, "\\2", 1}, {SH_GREAT, ">", 1}, {SH_TOKEN, "c", 1},
        {SH_TOKEN, "2\\>d", 1},
        {SH_TOKEN, "'2'", 1}, {SH_LESS, "<", 1}, {SH_TOKEN, "e", 1},
        {SH_IO_NUMBER, "01", 1}, {SH_LESSAND, "<&", 1}, {SH_TOKEN, "0", 1}, {}
    });
}

static void quoting(void)
{
    check_string("ab' | '\"cd\"''e\\ f \"$1\\\n$2\" 'a\\\nb' '' \"\"",
        (struct expected[]){
            {SH_TOKEN, "ab' | '\"cd\"''e\\ f", 1},
            {SH_TOKEN, "\"$1$2\"", 1}, {SH_TOKEN, "'a\\\nb'", 2},
            {SH_TOKEN, "''", 3}, {SH_TOKEN, "\"\"", 3}, {}
        });
    check_string("$'a\\' b\\n'c \"x\\\" y\" \\\\ # end\n", (struct expected[]){
        {SH_TOKEN, "$'a\\' b\\n'c", 1}, {SH_TOKEN, "\"x\\\" y\"", 1},
        {SH_TOKEN, "\\\\", 1}, {SH_NEWLINE, "\n", 1}, {}
    });
    const char *words[] = {
        "\"${v:-\"a b\"}\"", "\"${v:-\"a } b\"}tail\"",
        "\"${v:-\"${w:-\"a } b\"}\"}\"",
        "\"${v:-\\\"x y\\\"}\"", "\"${v:-a'b}\"",
        "${v:-'a } b'}tail", "\"${v:-a\\} b}\"", "\"${v#'a } b'}\"",
        "${x:-${y:=a b} c}", "${x:-\"a } b\"}", "x`printf 'a b'`y",
        "$((1 + (2 * ${n:-3})))", "\"$((1 + $((2 * 3))))\"",
        "a$(printf '%s' ')')b", "\"$(printf \"a ) b\")\"",
        "$( (printf '%s' hello) | cat )", "$(echo $(echo a) b)",
        "$(echo word#suffix)", "$(echo a # )\necho b)",
        "$(echo ${x:-)})", "$((1 + $(echo 2)))"
    };
    for (size_t i = 0; i < countof(words); ++i)
        check_string(words[i], (struct expected[]){{SH_TOKEN, words[i], 1}, {}});
}

static void check_field(locale_t syntax, const char *script, const char *text,
                        const char *marks)
{
    struct sh_input input = {.string = script};
    struct sh_lexer lexer = {.input = &input, .locale = syntax};
    struct sh_token token;
    assert(sh_lex(&lexer, &token) == SH_LEX_OK);
    assert(token.kind == SH_TOKEN);
    locale_t before = uselocale((locale_t)0);
    struct sh_field field;
    assert(sh_remove_quotes(&token, syntax, &field) == SH_LEX_OK);
    assert(uselocale((locale_t)0) == before);
    free(token.text);
    sh_input_destroy(&input);
    assert(strcmp(field.text, text) == 0);
    assert(field.length == strlen(text) && field.length == strlen(marks));
    for (size_t i = 0; i < field.length; ++i)
        assert(field.quoted[i] == (marks[i] == '1'));
    sh_field_destroy(&field);
    assert(!field.text && !field.quoted && !field.length);
}

static void quote_removal(void)
{
    check_field(startup, "abc\\", "abc", "000");
    check_field(startup, "\\", "", "");
    check_field(startup, "\"\"''$''", "", "");
    check_field(startup, "*\\*'?'[a]\"[b]\"", "**?[a][b]", "011000111");
    check_field(startup, "x\"a\\q\\$\\\"\"y", "xa\\q$\"y", "0111110");
    check_field(startup, "a$'\\x62\\143\\t'd", "abc\td", "01110");
    check_field(startup, "a'\\'b\\ c", "a\\b c", "01010");
    check_field(startup, "a\\\nb'c\nd'e", "abc\nde", "001110");
    check_field(startup, "'0123456789012345678901234567890123456789'x",
                "0123456789012345678901234567890123456789x",
                "11111111111111111111111111111111111111110");
}

static void dollar_single_quotes(void)
{
    /* Digits beyond either limit stay literal and quoted. */
    check_field(startup, "$'\\1017\\x417'", "A7A7", "1111");
    check_field(startup, "$'\\18\\12Z\\xAg'", "\0018\nZ\ng", "111111");
    check_field(startup, "$'\\3777\\xFFf'", "\3777\377f", "1111");
    check_field(startup, "$'\\x41bcdef\\102'", "AbcdefB", "1111111");

    /* A null truncates just this quoted segment. Escaped quotes in the
       discarded part cannot end it, and adjacent segments still expand. */
    check_field(startup, "$'\\0'", "", "");
    check_field(startup, "$'\\x00tail'", "", "");
    check_field(startup, "p$'ab\\0cd\\'ef\\x41\\cI'g$'h'", "pabgh", "01101");
    check_field(startup, "$'a\\x0z'b$'c\\000d'e", "abce", "1010");

    static const struct {
        const char *word;
        enum sh_lex_result error;
    } failures[] = {
        {"$'\\q'", SH_LEX_ESCAPE_UNKNOWN},
        {"$'\\\n'", SH_LEX_ESCAPE_UNKNOWN},
        {"$'\\x'", SH_LEX_ESCAPE_UNKNOWN},
        {"$'\\xG'", SH_LEX_ESCAPE_UNKNOWN},
        {"$'\\c'", SH_LEX_ESCAPE_UNKNOWN},
        {"$'\\c@'", SH_LEX_ESCAPE_UNKNOWN},
        {"$'\\c\\q'", SH_LEX_ESCAPE_UNKNOWN},
        {"$'\\400'", SH_LEX_ESCAPE_RANGE},
        {"$'\\7777'", SH_LEX_ESCAPE_RANGE},
        {"$'a\\0\\q'b", SH_LEX_ESCAPE_UNKNOWN},
        {"$'a\\x00\\400'b", SH_LEX_ESCAPE_RANGE}
    };
    for (size_t i = 0; i < countof(failures); ++i) {
        struct sh_input input = {.string = failures[i].word};
        struct sh_lexer lexer = {.input = &input, .locale = startup};
        struct sh_token token;
        assert(sh_lex(&lexer, &token) == SH_LEX_OK);
        assert(token.quoted && strcmp(token.text, failures[i].word) == 0);
        locale_t before = uselocale((locale_t)0);
        struct sh_field field;
        assert(sh_remove_quotes(&token, startup, &field) == failures[i].error);
        assert(uselocale((locale_t)0) == before);
        free(token.text);
        sh_input_destroy(&input);
    }
}

static void trailing_backslash(void)
{
    check_string("cmd abc\\", (struct expected[]){
        {SH_TOKEN, "cmd", 1}, {SH_TOKEN, "abc\\", 1}, {}
    });
    check_string("cmd \\", (struct expected[]){
        {SH_TOKEN, "cmd", 1}, {SH_TOKEN, "\\", 1}, {}
    });
    check_string("cmd \\\n", (struct expected[]){{SH_TOKEN, "cmd", 1}, {}});

    FILE *stream = tmpfile();
    assert(stream);
    assert(fputs("if\\", stream) >= 0);
    rewind(stream);
    struct sh_input input = {.stream = stream};
    struct sh_lexer lexer = {.input = &input, .locale = startup};
    struct sh_token token;
    assert(sh_lex(&lexer, &token) == SH_LEX_OK);
    assert(token.kind == SH_TOKEN && token.quoted);
    assert(strcmp(token.text, "if\\") == 0);
    free(token.text);
    assert(sh_lex(&lexer, &token) == SH_LEX_END);
    sh_input_destroy(&input);
    assert(fclose(stream) == 0);
}

static void io_location(void)
{
    /* A location's spelling determines the token. Name validation belongs
       to the parser, including when part of the name is quoted. */
    check_string("{a-b}>out {'fd'}<&0", (struct expected[]){
        {SH_IO_LOCATION, "{a-b}", 1}, {SH_GREAT, ">", 1}, {SH_TOKEN, "out", 1},
        {SH_IO_LOCATION, "{'fd'}", 1}, {SH_LESSAND, "<&", 1}, {SH_TOKEN, "0", 1}, {}
    });
    check_string("{fd}>out {in}<src {x}\\\n>>log", (struct expected[]){
        {SH_IO_LOCATION, "{fd}", 1}, {SH_GREAT, ">", 1}, {SH_TOKEN, "out", 1},
        {SH_IO_LOCATION, "{in}", 1}, {SH_LESS, "<", 1}, {SH_TOKEN, "src", 1},
        {SH_IO_LOCATION, "{x}", 1}, {SH_DGREAT, ">>", 2}, {SH_TOKEN, "log", 2}, {}
    });
    check_string("{}>a {fd} >b '{fd}'<c x{fd}>d", (struct expected[]){
        {SH_TOKEN, "{}", 1}, {SH_GREAT, ">", 1}, {SH_TOKEN, "a", 1},
        {SH_TOKEN, "{fd}", 1}, {SH_GREAT, ">", 1}, {SH_TOKEN, "b", 1},
        {SH_TOKEN, "'{fd}'", 1}, {SH_LESS, "<", 1}, {SH_TOKEN, "c", 1},
        {SH_TOKEN, "x{fd}", 1}, {SH_GREAT, ">", 1}, {SH_TOKEN, "d", 1}, {}
    });
}

static void names(void)
{
    assert(sh_is_name("Z", 1));
    assert(sh_is_name("_aBcD0123456789", 15));
    assert(!sh_is_name("", 0));
    assert(!sh_is_name("9_", 2));
    assert(!sh_is_name("a-b", 3));
    assert(!sh_is_name("a\0b", 3));

    struct sh_input input = {.string = "a\\\nb='x=y' ${v:=text} a\\=b \"c=d\""};
    struct sh_lexer lexer = {.input = &input, .locale = startup};
    struct sh_token token;
    assert(sh_lex(&lexer, &token) == SH_LEX_OK);
    assert(token.equal == 2 && sh_is_name(token.text, token.equal));
    assert(sh_is_assignment_word(&token));
    assert(token.quoted);
    free(token.text);
    for (size_t i = 0; i < 3; ++i) {
        assert(sh_lex(&lexer, &token) == SH_LEX_OK);
        assert(token.equal == SIZE_MAX);
        free(token.text);
    }
    assert(sh_lex(&lexer, &token) == SH_LEX_END);
    sh_input_destroy(&input);
}

static void assignment_prefixes(void)
{
    const struct {
        const char *script;
        bool assignment;
    } cases[] = {
        {"x=", true}, {"_a2='a b'", true}, {"x==y", true},
        {"x=$(y=z; echo a)", true}, {"=x", false}, {"a-b=x", false},
        {"7=x", false}, {"'x'=y", false}, {"a\\=b", false},
        {"${x:=a}", false}, {"$(a=b)", false}, {"x", false}
    };
    for (size_t i = 0; i < countof(cases); ++i) {
        struct sh_input input = {.string = cases[i].script};
        struct sh_lexer lexer = {.input = &input, .locale = startup};
        struct sh_token token;
        assert(sh_lex(&lexer, &token) == SH_LEX_OK);
        assert(token.kind == SH_TOKEN);
        assert(sh_is_assignment_word(&token) == cases[i].assignment);
        free(token.text);
        sh_input_destroy(&input);
    }
}

static void incomplete(void)
{
    const struct {
        const char *script;
        enum sh_lex_result result;
    } cases[] = {
        {"'abc", SH_LEX_SINGLE_QUOTE},
        {"$'\\'''abc", SH_LEX_SINGLE_QUOTE},
        {"$'abc\\'", SH_LEX_DOLLAR_QUOTE},
        {"\"abc\n", SH_LEX_DOUBLE_QUOTE},
        {"\"abc\\", SH_LEX_DOUBLE_QUOTE},
        {"${v:-abc\\", SH_LEX_PARAMETER},
        {"$(echo abc\\", SH_LEX_NESTED_COMMAND},
        {"${v:-a b", SH_LEX_PARAMETER},
        {"$((1 + (2", SH_LEX_ARITHMETIC},
        {"$((1)", SH_LEX_ARITHMETIC},
        {"$(echo ')'", SH_LEX_NESTED_COMMAND},
        {"`abc", SH_LEX_BACKQUOTE}
    };
    for (size_t i = 0; i < countof(cases); ++i) {
        struct sh_input input = {.string = cases[i].script};
        struct sh_lexer lexer = {.input = &input, .locale = startup};
        struct sh_token token;
        assert(sh_lex(&lexer, &token) == cases[i].result);
        sh_input_destroy(&input);
    }
}

static void shared_input(void)
{
    int fds[2];
    assert(pipe(fds) == 0);
    FILE *stream = fdopen(fds[0], "r");
    assert(stream && sh_prepare_stdin(stream) == 0);
    const char script[] = "read \\\nx\nvalue\nnext\n";
    assert(write(fds[1], script, sizeof script - 1) == sizeof script - 1);
    assert(close(fds[1]) == 0);

    struct sh_input input = {.stream = stream};
    struct sh_lexer lexer = {.input = &input, .locale = startup};
    check(&lexer, (struct expected[]){
        {SH_TOKEN, "read", 1}, {SH_TOKEN, "x", 2}, {SH_NEWLINE, "\n", 2}, {}
    });
    char value[6];
    assert(read(fds[0], value, sizeof value) == sizeof value);
    assert(memcmp(value, "value\n", sizeof value) == 0);
    check(&lexer, (struct expected[]){
        {SH_TOKEN, "next", 3}, {SH_NEWLINE, "\n", 3}, {}
    });
    sh_input_destroy(&input);
    assert(fclose(stream) == 0);
}

static void shebang(void)
{
    FILE *stream = tmpfile();
    assert(stream);
    assert(fputs("#!/some/other/interpreter -x\ncmd\n", stream) >= 0);
    rewind(stream);
    struct sh_input input = {.stream = stream};
    struct sh_lexer lexer = {.input = &input, .locale = startup};
    check(&lexer, (struct expected[]){
        {SH_NEWLINE, "\n", 1}, {SH_TOKEN, "cmd", 2}, {SH_NEWLINE, "\n", 2}, {}
    });
    sh_input_destroy(&input);
    assert(fclose(stream) == 0);
}

static void multibyte(void)
{
    locale_t utf8 = newlocale(LC_CTYPE_MASK, "C.UTF-8", (locale_t)0);
    if (!utf8)
        return;
    locale_t before = uselocale(utf8);
    assert(before);
    locale_t snapshot = duplocale(uselocale((locale_t)0));
    assert(snapshot);
    assert(uselocale(startup) == utf8);
    const char *word = "caf\xc3\xa9";
    struct sh_input input = {.string = "caf\xc3\xa9 \xe3\x80\x80x"};
    struct sh_lexer lexer = {.input = &input, .locale = snapshot};
    const char *last = iswblank_l(L'\u3000', snapshot) ? "x" : "\xe3\x80\x80x";
    check(&lexer, (struct expected[]){{SH_TOKEN, word, 1}, {SH_TOKEN, last, 1}, {}});
    assert(uselocale((locale_t)0) == startup);
    assert(!sh_is_name(word, strlen(word)));
    check_field(snapshot, "x'\xc3\xa9'\\\xc3\xa9*", "x\xc3\xa9\xc3\xa9*", "011110");
    sh_input_destroy(&input);
    assert(uselocale(before) == startup);
    freelocale(snapshot);
    freelocale(utf8);
}

static void syntax_bytes(void)
{
    /* Single-byte characters in the C startup locale (XBD 6.2). */
    check_string("\x80\xff|x", (struct expected[]){
        {SH_TOKEN, "\x80\xff", 1}, {SH_PIPE, "|", 1}, {SH_TOKEN, "x", 1}, {}
    });

    locale_t gbk = newlocale(LC_CTYPE_MASK, "zh_CN.gbk", (locale_t)0);
    if (!gbk)
        return;
    /* Each GBK pair contains a second byte that would be shell syntax
       on its own. Only the single-byte newline, | and > are delimiters. */
    struct sh_input input = {.string = "\x81\x5c\n\x81\x7c|{\x81\x7d>out"};
    struct sh_lexer lexer = {.input = &input, .locale = gbk};
    check(&lexer, (struct expected[]){
        {SH_TOKEN, "\x81\x5c", 1}, {SH_NEWLINE, "\n", 1},
        {SH_TOKEN, "\x81\x7c", 2}, {SH_PIPE, "|", 2},
        {SH_TOKEN, "{\x81\x7d", 2}, {SH_GREAT, ">", 2}, {SH_TOKEN, "out", 2}, {}
    });
    sh_input_destroy(&input);
    check_field(gbk, "\x81\x5c'\\'\\\x81\x5c", "\x81\x5c\\\x81\x5c", "00111");
    freelocale(gbk);
}

static void large_words(void)
{
    const size_t size = 1024 * 1024;
    char *text = malloc(size + 1);
    assert(text);
    memset(text, 'x', size);
    text[size] = '\0';
    check_string(text, (struct expected[]){{SH_TOKEN, text, 1}, {}});

    const size_t depth = 16384;
    char *p = text;
    for (size_t i = 0; i < depth; ++i) {
        memcpy(p, "${x:-", 5);
        p += 5;
    }
    *p++ = 'y';
    memset(p, '}', depth);
    p[depth] = '\0';
    check_string(text, (struct expected[]){{SH_TOKEN, text, 1}, {}});
    free(text);
}

int main(void)
{
    startup = duplocale(uselocale((locale_t)0));
    assert(startup);
    operators();
    boundaries();
    io_location();
    quoting();
    trailing_backslash();
    quote_removal();
    dollar_single_quotes();
    names();
    assignment_prefixes();
    incomplete();
    shared_input();
    shebang();
    multibyte();
    syntax_bytes();
    large_words();
    freelocale(startup);
}
