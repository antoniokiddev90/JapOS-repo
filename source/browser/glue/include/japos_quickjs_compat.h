#ifndef JAPOS_QUICKJS_COMPAT_H
#define JAPOS_QUICKJS_COMPAT_H
#include <stddef.h>
#define alloca __builtin_alloca
size_t malloc_usable_size(void *ptr);
long lrint(double x);
long long llrint(double x);
#endif
