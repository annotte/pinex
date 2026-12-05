#ifndef _MATH_H
#define _MATH_H
#define M_PI 3.14159265358979323846
#define HUGE_VAL (__builtin_huge_val())
static inline double fabs(double x) { return x < 0 ? -x : x; }
static inline float fabsf(float x) { return x < 0 ? -x : x; }
static inline double floor(double x) { int i = (int)x; return (x < 0 && x != i) ? i - 1.0 : i; }
static inline double ceil(double x) { int i = (int)x; return (x > 0 && x != i) ? i + 1.0 : i; }
static inline double fmod(double x, double y) { return x - (int)(x/y) * y; }
static inline double sqrt(double x) { return __builtin_sqrt(x); }
static inline double pow(double x, double y) { return __builtin_pow(x, y); }
static inline double log(double x) { return __builtin_log(x); }
static inline double log2(double x) { return __builtin_log2(x); }
static inline double log10(double x) { return __builtin_log10(x); }
static inline double exp(double x) { return __builtin_exp(x); }
static inline double sin(double x) { return __builtin_sin(x); }
static inline double cos(double x) { return __builtin_cos(x); }
static inline double tan(double x) { return __builtin_tan(x); }
static inline double atan(double x) { return __builtin_atan(x); }
static inline double atan2(double y, double x) { return __builtin_atan2(y, x); }
static inline double frexp(double x, int *e) { return __builtin_frexp(x, e); }
static inline double ldexp(double x, int e) { return __builtin_ldexp(x, e); }
static inline double ldexpl(double x, int e) { return __builtin_ldexp(x, e); }
static inline float ldexpf(float x, int e) { return __builtin_ldexpf(x, e); }
static inline double modf(double x, double *ip) { return __builtin_modf(x, ip); }
static inline double round(double x) { return __builtin_round(x); }
static inline double trunc(double x) { return __builtin_trunc(x); }
#endif
