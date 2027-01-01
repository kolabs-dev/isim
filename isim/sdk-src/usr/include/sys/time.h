#pragma once
#include <_isim_cdefs.h>
#include <sys/types.h>
#include <time.h>
__BEGIN_DECLS
struct timeval { time_t tv_sec; suseconds_t tv_usec; };
int gettimeofday(struct timeval *, void *);
int utimes(const char *, const struct timeval *);
__END_DECLS
