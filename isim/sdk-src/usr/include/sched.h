#pragma once
#include <_isim_cdefs.h>
__BEGIN_DECLS
struct sched_param { int sched_priority; char __opaque[4]; };   /* Darwin layout */
#define SCHED_OTHER 1
#define SCHED_RR 2
#define SCHED_FIFO 4
int sched_get_priority_min(int);
int sched_get_priority_max(int);
int sched_yield(void);
__END_DECLS
