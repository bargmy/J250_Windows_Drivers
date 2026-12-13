/* SPDX-License-Identifier: MIT.
 * Standard C99 prototypes omitted by the supplied legacy CRT headers.
 * Every declared function is an actual named export of the supplied ARMNT
 * luvcr120.dll. The build verifies this dependency; this is not a substitute
 * implementation or a claim that the DLL loads on an untested target OS.
 */
#ifndef J250_MATH_COMPAT_H
#define J250_MATH_COMPAT_H
#include <math.h>
__declspec(dllimport) float __cdecl roundf(float);
__declspec(dllimport) double __cdecl round(double);
__declspec(dllimport) float __cdecl rintf(float);
__declspec(dllimport) double __cdecl rint(double);
__declspec(dllimport) long __cdecl lrintf(float);
__declspec(dllimport) long __cdecl lrint(double);
__declspec(dllimport) long long __cdecl llrintf(float);
__declspec(dllimport) float __cdecl fminf(float, float);
__declspec(dllimport) float __cdecl fmaxf(float, float);
__declspec(dllimport) double __cdecl fmin(double, double);
__declspec(dllimport) double __cdecl fmax(double, double);
__declspec(dllimport) float __cdecl truncf(float);
__declspec(dllimport) double __cdecl trunc(double);
__declspec(dllimport) float __cdecl exp2f(float);
__declspec(dllimport) double __cdecl exp2(double);
__declspec(dllimport) float __cdecl log2f(float);
__declspec(dllimport) double __cdecl log2(double);
__declspec(dllimport) float __cdecl fmaf(float, float, float);
__declspec(dllimport) double __cdecl fma(double, double, double);
#define isnan(x) __builtin_isnan(x)
#define isfinite(x) __builtin_isfinite(x)
#define isinf(x) __builtin_isinf(x)
#define isnormal(x) __builtin_isnormal(x)
#define signbit(x) __builtin_signbit(x)
#define copysign _copysign
#define copysignf _copysignf
#endif
