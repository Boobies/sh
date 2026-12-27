#include "split.h"

#undef NDEBUG
#include <assert.h>
#include <locale.h>
#include <stdcountof.h>
#include <string.h>
#include <wctype.h>

static void check(struct sh_splitter s, const char *const *expected)
{
    assert(sh_split_init(&s) == SH_IFS_OK);
    struct sh_span field;
    size_t end = 0;
    while (*expected) {
        assert(sh_split_next(&s, &field));
        assert(field.offset >= end && field.offset <= s.length);
        assert(field.length <= s.length - field.offset);
        assert(field.length == strlen(*expected));
        assert(memcmp(s.text + field.offset, *expected, field.length) == 0);
        end = field.offset + field.length;
        ++expected;
    }
    assert(!sh_split_next(&s, &field));
    assert(!sh_split_next(&s, &field));
    sh_split_destroy(&s);
}

static void expansion(const char *ifs, const char *text, const char *const *expected)
{
    struct sh_span all = {0, strlen(text)};
    check((struct sh_splitter){text, all.length, &all, 1, .ifs = ifs}, expected);
}

static void defaults(void)
{
    expansion(nullptr, "", (const char *[]){nullptr});
    expansion(nullptr, "\n \t\t", (const char *[]){nullptr});
    expansion(nullptr, "  a  b \n c\t", (const char *[]){"a", "b", "c", nullptr});
    expansion(nullptr, "\r\v\f", (const char *[]){"\r\v\f", nullptr});
    expansion("", "", (const char *[]){nullptr});
    expansion("", "  a  b \n", (const char *[]){"  a  b \n", nullptr});
    check((struct sh_splitter){.text = ""}, (const char *[]){"", nullptr});
    check((struct sh_splitter){.text = "a b", .length = 3}, (const char *[]){"a b", nullptr});

    /* An empty expansion next to a quoting character survives until the
       later quote-removal step, including when IFS is empty. */
    struct sh_span absent = {0, 0};
    check((struct sh_splitter){"''", 2, &absent, 1, .ifs = ""},
          (const char *[]){"''", nullptr});
}

static void posix_bytes(void)
{
    /* XBD 6.2 gives every byte a character in the C and POSIX locales. */
    expansion("\xff", "x\xff\xffz", (const char *[]){"x", "", "z", nullptr});
    locale_t posix = newlocale(LC_CTYPE_MASK, "POSIX", (locale_t)0);
    assert(posix);
    locale_t previous = uselocale(posix);
    assert(previous);
    expansion("\x80", "x\x80z", (const char *[]){"x", "z", nullptr});
    assert(uselocale(previous) == posix);
    freelocale(posix);
}

static void mixed(void)
{
    const char ifs[] = " :";
    expansion(ifs, ":", (const char *[]){"", nullptr});
    expansion(ifs, "::a::", (const char *[]){"", "", "a", "", nullptr});
    expansion(ifs, " : a :  :b c : ", (const char *[]){"", "a", "", "b", "c", nullptr});
    expansion(ifs, "a\tb", (const char *[]){"a\tb", nullptr});
    expansion("\r\v\f:", "\r\va\f\r:\v:\fb\r", (const char *[]){"a", "", "b", nullptr});

    /* The leading and trailing spaces and the first colon are literal. */
    const char text[] = " a:b c : d ";
    const struct sh_span ranges[] = {{3, 3}, {6, 0}, {6, 4}};
    check((struct sh_splitter){text, sizeof text - 1, ranges, countof(ranges), .ifs = ifs},
          (const char *[]){" a:b", "c", "d ", nullptr});
}

static void invalid_ifs(const char *value)
{
    /* A valid first separator must not hide a later encoding error. */
    struct sh_splitter s = {.text = "a:b", .length = 3, .ifs = value};
    check(s, (const char *[]){"a:b", nullptr});
    const struct sh_span all = {0, s.length};
    s.expansions = &all;
    s.count = 1;
    assert(sh_split_init(&s) == SH_IFS_ENCODING);
    assert(!s.delimiters.characters && !s.delimiters.count);
}

static void locale_change(void)
{
    /* A1 A1 is two non-whitespace characters in C, an ideographic
       space in GBK and invalid in UTF-8. Keep the same IFS throughout. */
    const char ifs[] = ":\xa1\xa1";
    const char text[] = "\xa1\xa1x\xa1\xa1\xa1\xa1z";
    const struct sh_span all = {0, sizeof text - 1};
    struct sh_splitter s = {text, all.length, &all, 1, .ifs = ifs};
    check(s, (const char *[]){"", "", "x", "", "", "", "z", nullptr});
    locale_t gbk = newlocale(LC_CTYPE_MASK, "zh_CN.gbk", (locale_t)0);
    if (gbk) {
        locale_t previous = uselocale(gbk);
        assert(previous);
        if (iswspace(L'\u3000'))
            check(s, (const char *[]){"x", "z", nullptr});
        else
            check(s, (const char *[]){"", "x", "", "z", nullptr});
        assert(uselocale(previous) == gbk);
        freelocale(gbk);
    }
    locale_t utf8 = newlocale(LC_CTYPE_MASK, "C.UTF-8", (locale_t)0);
    if (utf8) {
        locale_t previous = uselocale(utf8);
        assert(previous);
        assert(sh_split_init(&s) == SH_IFS_ENCODING);
        assert(uselocale(previous) == utf8);
        freelocale(utf8);
    }
}

static void multibyte(void)
{
    locale_t utf8 = newlocale(LC_CTYPE_MASK, "C.UTF-8", (locale_t)0);
    if (!utf8)
        return;
    locale_t previous = uselocale(utf8);
    assert(previous);
    const char ifs[] = "\xc3\xa9";
    const char text[] = "a\xc3\xa9z";
    expansion(ifs, text, (const char *[]){"a", "z", nullptr});
    /* A delimiter cannot be assembled from two expansion results or from
       one expansion and a literal, even if the bytes are contiguous. */
    const struct sh_span ranges[] = {{0, 2}, {2, 2}};
    check((struct sh_splitter){text, sizeof text - 1, ranges, 2, .ifs = ifs},
          (const char *[]){text, nullptr});
    check((struct sh_splitter){text, sizeof text - 1, ranges, 1, .ifs = ifs},
          (const char *[]){text, nullptr});
    expansion(ifs, "\xff\xc3\xa9\x80", (const char *[]){"\xff", "\x80", nullptr});

    const char space[] = "\xe3\x80\x80";
    const char spaces[] = "\xe3\x80\x80\xe3\x80\x80";
    expansion(nullptr, spaces, (const char *[]){spaces, nullptr});
    if (iswspace(L'\u3000'))
        expansion(space, spaces, (const char *[]){nullptr});
    else
        expansion(space, spaces, (const char *[]){"", "", nullptr});

    invalid_ifs(":\xff");
    invalid_ifs(":\xe3\x80");
    assert(uselocale(previous) == utf8);
    freelocale(utf8);
}

int main(void)
{
    defaults();
    posix_bytes();
    mixed();
    locale_change();
    multibyte();
}
