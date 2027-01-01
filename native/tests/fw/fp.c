/* 單精度 FPU:主機與目標各跑一次,輸出必須逐字相同。NaN 只比較是否為 NaN(酬載規則在 fpnan 檢查)。 */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
typedef uint32_t u;
static u seed = 0x13579BDF;
static u rnd(void) { seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5; return seed; }
static float F(u v) { float f; memcpy(&f, &v, 4); return f; }
static u B(float f) { u v; memcpy(&v, &f, 4); return v; }
static const u edge[] = {0, 0x80000000, 1, 0x80000001, 0x7FFFFF, 0x800000, 0x7F7FFFFF, 0xFF7FFFFF, 0x7F800000, 0xFF800000, 0x3F800000, 0xBF800000, 0x3F000000, 0x4B000000, 0x4F000000, 0xCF000000, 0x4F800000, 0x33800000, 0x3FC00000, 0x40200000};
static u val(void) { u k = rnd() % 8; return k < 2 ? edge[rnd() % 20] : k < 6 ? (rnd() & 0x807FFFFF) | (110 + rnd() % 40) << 23 : rnd(); }
static u h = 2166136261u;
static void mix(float f) { u v = f != f ? 0x7FC00000 : B(f); for (int i = 0; i < 4; i++) { h = (h ^ (v & 255)) * 16777619u; v >>= 8; } }
static void mixu(u v) { for (int i = 0; i < 4; i++) { h = (h ^ (v & 255)) * 16777619u; v >>= 8; } }
#ifdef __arm__
#define OP3(op) ({ float r = c; __asm volatile(op " %0,%1,%2" : "+t"(r) : "t"(a), "t"(b)); r; })
static float fma1(float a, float b, float c) { return OP3("vfma.f32"); }
static float fms1(float a, float b, float c) { return OP3("vfms.f32"); }
static float fnma1(float a, float b, float c) { return OP3("vfnma.f32"); }
static float fnms1(float a, float b, float c) { return OP3("vfnms.f32"); }
static float mla(float a, float b, float c) { return OP3("vmla.f32"); }
static float mls(float a, float b, float c) { return OP3("vmls.f32"); }
static float nmla(float a, float b, float c) { return OP3("vnmla.f32"); }
static float nmls(float a, float b, float c) { return OP3("vnmls.f32"); }
static float sq(float a) { float r; __asm volatile("vsqrt.f32 %0,%1" : "=t"(r) : "t"(a)); return r; }
static u toi(float a, int s, int near) { float r; if (s) { if (near) __asm volatile("vcvtr.s32.f32 %0,%1" : "=t"(r) : "t"(a)); else __asm volatile("vcvt.s32.f32 %0,%1" : "=t"(r) : "t"(a)); } else { if (near) __asm volatile("vcvtr.u32.f32 %0,%1" : "=t"(r) : "t"(a)); else __asm volatile("vcvt.u32.f32 %0,%1" : "=t"(r) : "t"(a)); } return B(r); }
static u fix(float a) { __asm volatile("vcvt.s32.f32 %0,%0,#15" : "+t"(a)); return B(a); }
static float unfix(u v) { float a = F(v); __asm volatile("vcvt.f32.s32 %0,%0,#15" : "+t"(a)); return a; }
static float unfixu16(u v) { float a = F(v); __asm volatile("vcvt.f32.u16 %0,%0,#4" : "+t"(a)); return a; }
static u half(float a) { float r = 0; __asm volatile("vcvtb.f16.f32 %0,%1" : "+t"(r) : "t"(a)); return B(r) & 0xFFFF; }
static float unhalf(u v) { float r; __asm volatile("vcvtt.f32.f16 %0,%1" : "=t"(r) : "t"(F(v << 16))); return r; }
static u cmp4(float a, float b) { u f; __asm volatile("vcmp.f32 %1,%2\n vmrs %0,fpscr" : "=r"(f) : "t"(a), "t"(b)); return f >> 28; }
#else
typedef __float128 Q;
/* 113 位元仍不足以容納相差極大的兩數:以捨入誤差的方向微調,避免二次捨入 */
static float once(Q p, Q c) { Q t = p + c; if (t - t != 0) return (float)t; Q bb = t - p, e = (p - (t - bb)) + (c - bb); if (e != 0) { Q n = t * 0x1p-100; if (n < 0) n = -n; t += e > 0 ? n : -n; } return (float)t; }
static float fma1(float a, float b, float c) { return once((Q)a * b, c); }
static float fms1(float a, float b, float c) { return once(-(Q)a * b, c); }
static float fnma1(float a, float b, float c) { return once(-(Q)a * b, -(Q)c); }
static float fnms1(float a, float b, float c) { return once((Q)a * b, -(Q)c); }
static float mla(float a, float b, float c) { volatile float p = a * b; return c + p; }
static float mls(float a, float b, float c) { volatile float p = a * b; return c + -p; }
static float nmla(float a, float b, float c) { volatile float p = a * b; return -c + -p; }
static float nmls(float a, float b, float c) { volatile float p = a * b; return -c + p; }
static float sq(float a) { return sqrtf(a); }
static u toi(float a, int s, int near) { double d = a; if (d != d) return 0; if (near) d = nearbyint(d); else d = trunc(d); return s ? d >= 2147483648.0 ? 0x7FFFFFFF : d < -2147483648.0 ? 0x80000000 : (u)(int32_t)d : d >= 4294967296.0 ? 0xFFFFFFFF : d < 0 ? 0 : (u)d; }
static u fix(float a) { double d = a; if (d != d) return 0; d = trunc(d * 32768); return d >= 2147483648.0 ? 0x7FFFFFFF : d < -2147483648.0 ? 0x80000000 : (u)(int32_t)d; }
static float unfix(u v) { return (float)((double)(int32_t)v / 32768); }
static float unfixu16(u v) { return (float)(v & 0xFFFF) / 16; }
static u half(float a) { if (a != a) return 0x7E00 | (B(a) >> 16 & 0x8000) | (B(a) >> 13 & 0x1FF); _Float16 f = (_Float16)a; uint16_t v; memcpy(&v, &f, 2); return v; }
static float unhalf(u v) { uint16_t x = (uint16_t)v; _Float16 f; memcpy(&f, &x, 2); return (float)f; }
static u cmp4(float a, float b) { return a != a || b != b ? 3 : a == b ? 6 : a < b ? 8 : 2; }
#endif
#define T(name, body) do { h = 2166136261u; for (int i = 0; i < 6000; i++) { volatile float a = F(val()), b = F(val()), c = F(val()); (void)a; (void)b; (void)c; body; } printf("%-7s %08lx\n", name, (unsigned long)h); } while (0)
int main(void) {
    T("add", mix(a + b)); T("sub", mix(a - b)); T("mul", mix(a * b)); T("div", mix(a / b)); T("sqrt", mix(sq(a)));
    T("fma", mix(fma1(a, b, c))); T("fms", mix(fms1(a, b, c))); T("fnma", mix(fnma1(a, b, c))); T("fnms", mix(fnms1(a, b, c)));
    T("fmacanc", float t = a * b; mix(fma1(a, b, -t)));
    T("mla", mix(mla(a, b, c))); T("mls", mix(mls(a, b, c))); T("nmla", mix(nmla(a, b, c))); T("nmls", mix(nmls(a, b, c)));
    T("s32", mixu(toi(a, 1, 0))); T("u32", mixu(toi(a, 0, 0))); T("s32r", mixu(toi(a, 1, 1))); T("u32r", mixu(toi(a, 0, 1)));
    T("fix", mixu(fix(a))); T("unfix", mix(unfix(rnd()))); T("unfix16", mix(unfixu16(rnd()))); T("fromint", u v = rnd() >> (rnd() & 31); mix((float)(int32_t)v); mix((float)v));
    T("half", mixu(half(a))); T("unhalf", mix(unhalf(rnd() & 0xFFFF))); T("cmp", mixu(cmp4(a, b))); T("neg", mix(-a); mix(fabsf(b)));
    exit(0);
}
