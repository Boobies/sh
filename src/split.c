#include "split.h"

#include <ctype.h>
#include <langinfo.h>
#include <locale.h>
#include <stdcountof.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <wchar.h>
#include <wctype.h>

struct sh_delimiter {
    const char *bytes;
    size_t length;
    bool whitespace;
};

/* XBD 6.2 requires all 256 bytes to be valid in the POSIX locale.
   Older glibc rejects high bytes in mbrtowc and lacks getlocalename_l. */
static bool posix_ctype(void)
{
#if _POSIX_VERSION >= 202405L
    const char *name = getlocalename_l(LC_CTYPE, uselocale((locale_t)0));
#elif defined _NL_LOCALE_NAME
    const char *name = nl_langinfo(_NL_LOCALE_NAME(LC_CTYPE));
#else
    const char *name = uselocale((locale_t)0) == LC_GLOBAL_LOCALE ?
                       setlocale(LC_CTYPE, nullptr) : nullptr;
#endif
    return name && (!strcmp(name, "C") || !strcmp(name, "POSIX"));
}

void sh_ifs_destroy(struct sh_ifs *ifs)
{
    free(ifs->characters);
    *ifs = (struct sh_ifs){};
}

enum sh_ifs_result sh_ifs_init(struct sh_ifs *ifs, const char *value)
{
    *ifs = (struct sh_ifs){};
    size_t left = strlen(value);
    if (!left)
        return SH_IFS_OK;
    ifs->characters = calloc(left, sizeof *ifs->characters);
    if (!ifs->characters)
        return SH_IFS_NOMEM;

    if (MB_CUR_MAX == 1 && posix_ctype()) {
        for (size_t i = 0; i < left; ++i)
            ifs->characters[i] = (struct sh_delimiter){
                value + i, 1, isspace((unsigned char)value[i])
            };
        ifs->count = left;
        return SH_IFS_OK;
    }

    mbstate_t state = {};
    while (left) {
        wchar_t c;
        size_t n = mbrtowc(&c, value, left, &state);
        if (n == (size_t)-1 || n == (size_t)-2) {
            sh_ifs_destroy(ifs);
            return SH_IFS_ENCODING;
        }
        bool whitespace = c == L' ' || c == L'\t' || c == L'\n' ||
                          iswspace((wint_t)c);
        ifs->characters[ifs->count++] = (struct sh_delimiter){value, n, whitespace};
        value += n;
        left -= n;
    }
    return SH_IFS_OK;
}

enum sh_ifs_result sh_split_init(struct sh_splitter *s)
{
    s->offset = s->index = 0;
    s->done = false;
    if (!s->count || !s->ifs) {
        s->delimiters = (struct sh_ifs){};
        return SH_IFS_OK;
    }
    return sh_ifs_init(&s->delimiters, s->ifs);
}

void sh_split_destroy(struct sh_splitter *s)
{
    sh_ifs_destroy(&s->delimiters);
}

/* Match the original byte sequence of an IFS character. Expansion output
   can contain arbitrary bytes, including incomplete multibyte characters. */
static const struct sh_delimiter *delimiter(struct sh_splitter *s)
{
    static const struct sh_delimiter defaults[] = {
        {" ", 1, true}, {"\t", 1, true}, {"\n", 1, true}
    };
    const struct sh_delimiter *characters = s->ifs ? s->delimiters.characters : defaults;
    size_t count = s->ifs ? s->delimiters.count : countof(defaults);

    while (s->index < s->count) {
        struct sh_span span = s->expansions[s->index];
        if (s->offset < span.offset)
            return nullptr;
        size_t used = s->offset - span.offset;
        if (used < span.length) {
            for (size_t i = 0; i < count; ++i) {
                const struct sh_delimiter *d = &characters[i];
                if (d->length <= span.length - used &&
                    memcmp(s->text + s->offset, d->bytes, d->length) == 0)
                    return d;
            }
            return nullptr;
        }
        ++s->index;
    }
    return nullptr;
}

bool sh_split_next(struct sh_splitter *s, struct sh_span *result)
{
    if (s->done)
        return false;
    if (!s->count) {
        /* Even an empty field survives if it has no unquoted expansion. */
        s->done = true;
        *result = (struct sh_span){0, s->length};
        return true;
    }

    while (s->offset < s->length) {
        size_t start = s->offset;
        const struct sh_delimiter *d = nullptr;
        while (s->offset < s->length && !(d = delimiter(s)))
            ++s->offset;
        size_t length = s->offset - start;

        /* IFS whitespace and one adjacent non-whitespace delimiter
           terminate the same candidate. Only the latter can terminate
           an empty candidate. A final separator starts no new field. */
        while (d && d->whitespace) {
            s->offset += d->length;
            d = delimiter(s);
        }
        if (d)
            s->offset += d->length;
        if (length || d) {
            *result = (struct sh_span){start, length};
            return true;
        }
    }
    s->done = true;
    return false;
}
