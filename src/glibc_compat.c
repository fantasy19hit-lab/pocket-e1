/* Bind math symbols introduced in glibc 2.27/2.29 back to GLIBC_2.17
 * so ARM64 binaries built on Debian Bullseye run natively on Sogou E1 (glibc 2.26). */
#ifdef __linux__
#include <math.h>

double __exp_217(double x);
double __log_217(double x);
double __pow_217(double x, double y);
float  __expf_217(float x);

__asm__(".symver __exp_217,exp@GLIBC_2.17");
__asm__(".symver __log_217,log@GLIBC_2.17");
__asm__(".symver __pow_217,pow@GLIBC_2.17");
__asm__(".symver __expf_217,expf@GLIBC_2.17");

double __wrap_exp(double x)            { return __exp_217(x); }
double __wrap_log(double x)            { return __log_217(x); }
double __wrap_pow(double x, double y)  { return __pow_217(x, y); }
float  __wrap_expf(float x)            { return __expf_217(x); }
#endif
