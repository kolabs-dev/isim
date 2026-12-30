#ifndef _ASSERT_H_
#define _ASSERT_H_
#include <_isim_cdefs.h>
__BEGIN_DECLS
void __assert_rtn(const char *func, const char *file, int line, const char *expr) __attribute__((noreturn));
__END_DECLS
#endif

#undef assert
#ifdef NDEBUG
#define assert(e) ((void)0)
#else
#define assert(e) ((e) ? (void)0 : __assert_rtn(__func__, __FILE__, __LINE__, #e))
#endif
