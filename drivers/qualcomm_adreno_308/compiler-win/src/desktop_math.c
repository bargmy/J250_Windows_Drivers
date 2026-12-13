/* SPDX-License-Identifier: MIT
 * Windows RT desktop CRT math thunks for ARMv7 VFPv4, nearest-even mode.
 * Private compiler build only. */
#include <stdint.h>
#include <math.h>
static double near_even(double x){
 if(!(fabs(x)<4503599627370496.0))return x;
 double c=__builtin_signbit(x)?-4503599627370496.0:4503599627370496.0;
 volatile double y=x+c;
 return __builtin_copysign(y-c,x);
}
static float near_f(float x){return (float)near_even(x);}
static long near_l(float x){return (long)near_even(x);}
static long long near_ll(float x){return (long long)near_even(x);}
static double cut(double x){return x<0?ceil(x):floor(x);}
static float cut_f(float x){return (float)cut(x);}
static double minimum(double a,double b){return __builtin_isnan(b)||a<b||(a==b&&__builtin_signbit(a))?a:b;}
static double maximum(double a,double b){return __builtin_isnan(b)||a>b||(a==b&&!__builtin_signbit(a))?a:b;}
static float minimum_f(float a,float b){return (float)minimum(a,b);}
static float maximum_f(float a,float b){return (float)maximum(a,b);}
static float exp_f(float x){return (float)pow(2.0,(double)x);}
static float log_f(float x){return (float)(log((double)x)*1.4426950408889634074);}
static double fused(double a,double b,double c){
 __asm__("vfma.f64 %P0, %P1, %P2" : "+w"(c) : "w"(a),"w"(b)); return c;
}
static float fused_f(float a,float b,float c){
 __asm__("vfma.f32 %0, %1, %2" : "+t"(c) : "t"(a),"t"(b)); return c;
}
#define SLOT(name,func) __typeof__(&func) const __imp_##name=&func
SLOT(rint,near_even);SLOT(rintf,near_f);SLOT(lrintf,near_l);SLOT(llrintf,near_ll);
SLOT(trunc,cut);SLOT(truncf,cut_f);SLOT(fmin,minimum);SLOT(fmax,maximum);
SLOT(fminf,minimum_f);SLOT(fmaxf,maximum_f);SLOT(exp2f,exp_f);SLOT(log2f,log_f);
SLOT(fma,fused);SLOT(fmaf,fused_f);
