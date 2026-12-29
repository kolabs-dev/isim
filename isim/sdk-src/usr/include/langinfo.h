#pragma once
#include <_isim_cdefs.h>
__BEGIN_DECLS
typedef int nl_item;
#define CODESET 0
#define D_T_FMT 1
#define D_FMT 2
#define T_FMT 3
#define T_FMT_AMPM 4
char *nl_langinfo(nl_item);
__END_DECLS
