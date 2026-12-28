#ifndef SH_CHARACTERS_H
#define SH_CHARACTERS_H

#include <langinfo.h>
#include <locale.h>
#include <string.h>
#include <unistd.h>

/* XBD 6.2 requires all 256 bytes to be valid in the POSIX locale.
   Older glibc rejects high bytes in mbrtowc and lacks getlocalename_l. */
static inline bool sh_posix_ctype(void)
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

#endif
