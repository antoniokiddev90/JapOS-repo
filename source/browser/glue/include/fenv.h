#ifndef JAPOS_BROWSER_GLUE_FENV_H
#define JAPOS_BROWSER_GLUE_FENV_H
typedef unsigned int fenv_t;
typedef unsigned int fexcept_t;
#define FE_INVALID 0x01
#define FE_DIVBYZERO 0x04
#define FE_OVERFLOW 0x08
#define FE_UNDERFLOW 0x10
#define FE_INEXACT 0x20
#define FE_ALL_EXCEPT 0x3f
#define FE_TONEAREST 0x0000
#define FE_DOWNWARD 0x0400
#define FE_UPWARD 0x0800
#define FE_TOWARDZERO 0x0c00
int fegetround(void);
int fesetround(int rounding_mode);
#endif
