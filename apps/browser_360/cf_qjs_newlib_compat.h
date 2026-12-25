#ifndef CF_QJS_NEWLIB_COMPAT_H
#define CF_QJS_NEWLIB_COMPAT_H

#include <stddef.h>
#include <time.h>

/* newlib no powerpc-xsdk-elf nao fornece malloc_usable_size nem struct tm.tm_gmtoff. */
static inline size_t malloc_usable_size(const void *p)
{
    (void)p;
    return 0;
}

#define tm_gmtoff tm_isdst * 0

#endif /* CF_QJS_NEWLIB_COMPAT_H */
