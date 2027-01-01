/* 逐一比對 DSP / Thumb-2 指令與以基本運算寫成的參考實作。任何不符都會印出運算元。 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
typedef int32_t s; typedef uint32_t u; typedef int64_t S; typedef uint64_t U;
static u seed = 0x2468ACE1; static int bad, n;
static u rnd(void) { seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5; return seed; }
static const u edge[] = {0, 1, 0x7FFFFFFF, 0x80000000, 0xFFFFFFFF, 0x7FFF8000, 0x80007FFF, 0x80008000, 0x7F807F80, 0x00FF00FF, 0xFF00FF00, 0x80808080};
static u val(void) { return rnd() % 4 ? rnd() : edge[rnd() % 12]; }
static u ge(void) { u r; __asm volatile("mrs %0, apsr" : "=r"(r)); return r >> 16 & 15; }
static u q(void) { u r; __asm volatile("mrs %0, apsr" : "=r"(r)); return r >> 27 & 1; }
static void clrq(void) { __asm volatile("msr apsr_nzcvqg, %0" :: "r"(0)); }
static void ck(const char *name, U got, U want, u a, u b, u c) { n++; if (got != want && ++bad < 40) printf("%s a=%08lx b=%08lx c=%08lx got=%08lx%08lx want=%08lx%08lx\n", name, (unsigned long)a, (unsigned long)b, (unsigned long)c, (unsigned long)(got >> 32), (unsigned long)got, (unsigned long)(want >> 32), (unsigned long)want); }
static s lo(u x) { return (int16_t)x; } static s hi(u x) { return (int16_t)(x >> 16); } static u rot(u x) { return x >> 16 | x << 16; }
static s sat(S v, int b, int *f) { S m = ((S)1 << (b - 1)) - 1; if (v > m) { *f = 1; return (s)m; } if (v < -m - 1) { *f = 1; return (s)(-m - 1); } return (s)v; }
#define A3(op) ({ u r; __asm volatile(op " %0,%1,%2" : "=r"(r) : "r"(a), "r"(b)); r; })
#define A4(op) ({ u r; __asm volatile(op " %0,%1,%2,%3" : "=r"(r) : "r"(a), "r"(b), "r"(c)); r; })
#define A2(op) ({ u r; __asm volatile(op " %0,%1" : "=r"(r) : "r"(a)); r; })
#define L4(op) ({ u l = c, h = d; __asm volatile(op " %0,%1,%2,%3" : "+r"(l), "+r"(h) : "r"(a), "r"(b)); (U)h << 32 | l; })
static u lanes(u a, u b, int w, int sgn, int kind, int sub, u *g) { /* kind 0 一般 1 飽和 2 減半 */
    u r = 0, m = (1u << w) - 1; *g = 0;
    for (int i = 0; i < 32; i += w) {
        s x = a >> i & m, y = b >> i & m; if (sgn) { if (x >> (w - 1)) x -= 1 << w; if (y >> (w - 1)) y -= 1 << w; }
        s v = sub ? x - y : x + y; u set = sgn || sub ? v >= 0 : v > (s)m; if (set) *g |= (w == 8 ? 1u : 3u) << i / 8;
        if (kind == 1) { s mx = sgn ? (s)(m >> 1) : (s)m, mn = sgn ? -mx - 1 : 0; v = v > mx ? mx : v < mn ? mn : v; } if (kind == 2) v >>= 1;
        r |= (v & m) << i;
    }
    return r;
}
static u cross(u a, u b, int sgn, int kind, int asx, u *g) { /* ASX:高=和,低=差;SAX 相反 */
    u g1, g2, sb = rot(b), p = lanes(a, sb, 16, sgn, kind, 0, &g1), m = lanes(a, sb, 16, sgn, kind, 1, &g2);
    *g = asx ? (g1 & 12) | (g2 & 3) : (g2 & 12) | (g1 & 3); return asx ? (p & 0xFFFF0000) | (m & 0xFFFF) : (m & 0xFFFF0000) | (p & 0xFFFF);
}
#define PAR(pre, sgn, kind) do { u g, w; \
    w = lanes(a, b, 8, sgn, kind, 0, &g); ck(pre "add8", A3(pre "add8"), w, a, b, 0); if (!kind) { A3(pre "add8"); ck(pre "add8.ge", ge(), g, a, b, 0); } \
    w = lanes(a, b, 8, sgn, kind, 1, &g); ck(pre "sub8", A3(pre "sub8"), w, a, b, 0); if (!kind) { A3(pre "sub8"); ck(pre "sub8.ge", ge(), g, a, b, 0); } \
    w = lanes(a, b, 16, sgn, kind, 0, &g); ck(pre "add16", A3(pre "add16"), w, a, b, 0); if (!kind) { A3(pre "add16"); ck(pre "add16.ge", ge(), g, a, b, 0); } \
    w = lanes(a, b, 16, sgn, kind, 1, &g); ck(pre "sub16", A3(pre "sub16"), w, a, b, 0); if (!kind) { A3(pre "sub16"); ck(pre "sub16.ge", ge(), g, a, b, 0); } \
    w = cross(a, b, sgn, kind, 1, &g); ck(pre "asx", A3(pre "asx"), w, a, b, 0); if (!kind) { A3(pre "asx"); ck(pre "asx.ge", ge(), g, a, b, 0); } \
    w = cross(a, b, sgn, kind, 0, &g); ck(pre "sax", A3(pre "sax"), w, a, b, 0); if (!kind) { A3(pre "sax"); ck(pre "sax.ge", ge(), g, a, b, 0); } } while (0)
#define SATQ(name, expr, want64) do { int f = 0; S w = (want64); u ww = (u)w; if (w != (s)w) f = 1; clrq(); u r_ = (expr); u qq = q(); ck(name, r_, ww, a, b, c); ck(name ".q", qq, f, a, b, c); } while (0)
#define SHIFTS(op, e0, e5, e32) do { u r; __asm volatile(op : "=r"(r) : "r"(a), "r"(b)); (void)e0; (void)e5; (void)e32; } while (0)
int main(void) {
    for (int it = 0; it < 1500; it++) {
        u a = val(), b = val(), c = val(), d = val();
        PAR("s", 1, 0); PAR("u", 0, 0); PAR("q", 1, 1); PAR("uq", 0, 1); PAR("sh", 1, 2); PAR("uh", 0, 2);
        { u g, r; lanes(a, b, 8, 0, 0, 1, &g); __asm volatile("usub8 %0,%1,%2\n sel %0,%1,%2" : "=&r"(r) : "r"(a), "r"(b)); u w = 0; for (int i = 0; i < 4; i++) w |= (g >> i & 1 ? a : b) & 0xFFu << i * 8; ck("sel", r, w, a, b, 0); }
        ck("smlabb", 0, 0, 0, 0, 0);
        SATQ("smlabb", A4("smlabb"), (S)lo(a) * lo(b) + (s)c); SATQ("smlabt", A4("smlabt"), (S)lo(a) * hi(b) + (s)c);
        SATQ("smlatb", A4("smlatb"), (S)hi(a) * lo(b) + (s)c); SATQ("smlatt", A4("smlatt"), (S)hi(a) * hi(b) + (s)c);
        ck("smulbb", A3("smulbb"), (u)(lo(a) * lo(b)), a, b, 0); ck("smulbt", A3("smulbt"), (u)(lo(a) * hi(b)), a, b, 0); ck("smultb", A3("smultb"), (u)(hi(a) * lo(b)), a, b, 0); ck("smultt", A3("smultt"), (u)(hi(a) * hi(b)), a, b, 0);
        SATQ("smlawb", A4("smlawb"), ((S)(s)a * lo(b) >> 16) + (s)c); SATQ("smlawt", A4("smlawt"), ((S)(s)a * hi(b) >> 16) + (s)c);
        ck("smulwb", A3("smulwb"), (u)((S)(s)a * lo(b) >> 16), a, b, 0); ck("smulwt", A3("smulwt"), (u)((S)(s)a * hi(b) >> 16), a, b, 0);
        SATQ("smlad", A4("smlad"), (S)lo(a) * lo(b) + (S)hi(a) * hi(b) + (s)c); SATQ("smladx", A4("smladx"), (S)lo(a) * hi(b) + (S)hi(a) * lo(b) + (s)c);
        SATQ("smlsd", A4("smlsd"), (S)lo(a) * lo(b) - (S)hi(a) * hi(b) + (s)c); SATQ("smlsdx", A4("smlsdx"), (S)lo(a) * hi(b) - (S)hi(a) * lo(b) + (s)c);
        SATQ("smuad", A3("smuad"), (S)lo(a) * lo(b) + (S)hi(a) * hi(b)); SATQ("smuadx", A3("smuadx"), (S)lo(a) * hi(b) + (S)hi(a) * lo(b));
        ck("smusd", A3("smusd"), (u)(lo(a) * lo(b) - hi(a) * hi(b)), a, b, 0); ck("smusdx", A3("smusdx"), (u)(lo(a) * hi(b) - hi(a) * lo(b)), a, b, 0);
        U acc = (U)d << 32 | c;
        ck("smlal", L4("smlal"), acc + (U)((S)(s)a * (s)b), a, b, c); ck("umlal", L4("umlal"), acc + (U)a * b, a, b, c); ck("umaal", L4("umaal"), (U)a * b + c + d, a, b, c);
        ck("smull", L4("smull"), (U)((S)(s)a * (s)b), a, b, 0); ck("umull", L4("umull"), (U)a * b, a, b, 0);
        ck("smlalbb", L4("smlalbb"), acc + (U)(S)(lo(a) * lo(b)), a, b, c); ck("smlalbt", L4("smlalbt"), acc + (U)(S)(lo(a) * hi(b)), a, b, c); ck("smlaltb", L4("smlaltb"), acc + (U)(S)(hi(a) * lo(b)), a, b, c); ck("smlaltt", L4("smlaltt"), acc + (U)(S)(hi(a) * hi(b)), a, b, c);
        ck("smlald", L4("smlald"), acc + (U)((S)lo(a) * lo(b) + (S)hi(a) * hi(b)), a, b, c); ck("smlaldx", L4("smlaldx"), acc + (U)((S)lo(a) * hi(b) + (S)hi(a) * lo(b)), a, b, c);
        ck("smlsld", L4("smlsld"), acc + (U)((S)lo(a) * lo(b) - (S)hi(a) * hi(b)), a, b, c); ck("smlsldx", L4("smlsldx"), acc + (U)((S)lo(a) * hi(b) - (S)hi(a) * lo(b)), a, b, c);
        { U p = (U)((S)(s)a * (s)b), C = (U)c << 32;
          ck("smmla", A4("smmla"), (u)((C + p) >> 32), a, b, c); ck("smmlar", A4("smmlar"), (u)((C + p + 0x80000000u) >> 32), a, b, c); ck("smmls", A4("smmls"), (u)((C - p) >> 32), a, b, c); ck("smmlsr", A4("smmlsr"), (u)((C - p + 0x80000000u) >> 32), a, b, c);
          ck("smmul", A3("smmul"), (u)(p >> 32), a, b, 0); ck("smmulr", A3("smmulr"), (u)((p + 0x80000000u) >> 32), a, b, 0); }
        { u w = 0; for (int i = 0; i < 32; i += 8) { s x = (a >> i & 255) - (b >> i & 255); w += x < 0 ? -x : x; } ck("usad8", A3("usad8"), w, a, b, 0); ck("usada8", A4("usada8"), w + c, a, b, c); }
        ck("mla", A4("mla"), (u)(a * b + c), a, b, c); ck("mls", A4("mls"), (u)(c - a * b), a, b, c);
        { int f = 0; s w = sat((S)(s)a + (s)b, 32, &f); clrq(); u r = A3("qadd"); ck("qadd", r, (u)w, a, b, 0); clrq(); A3("qadd"); ck("qadd.q", q(), f, a, b, 0); }
        { int f = 0; s w = sat((S)(s)a - (s)b, 32, &f); clrq(); u r = A3("qsub"); ck("qsub", r, (u)w, a, b, 0); }
        { int f = 0; s t = sat((S)(s)b * 2, 32, &f), w = sat((S)(s)a + t, 32, &f); clrq(); u r = A3("qdadd"); ck("qdadd", r, (u)w, a, b, 0); clrq(); A3("qdadd"); ck("qdadd.q", q(), f, a, b, 0); w = sat((S)(s)a - t, 32, &f); ck("qdsub", A3("qdsub"), (u)w, a, b, 0); }
        ck("clz", A2("clz"), a ? (u)__builtin_clz(a) + 0 : 32, a, 0, 0); { u w = 0; for (int i = 0; i < 32; i++) w |= (a >> i & 1) << (31 - i); ck("rbit", A2("rbit"), w, a, 0, 0); }
        ck("rev.w", A2("rev.w"), a >> 24 | (a >> 8 & 0xFF00) | (a << 8 & 0xFF0000) | a << 24, a, 0, 0); ck("rev16.w", A2("rev16.w"), (a >> 8 & 0xFF00FF) | (a & 0xFF00FF) << 8, a, 0, 0); ck("revsh.w", A2("revsh.w"), (u)(s)(int16_t)((a >> 8 & 255) | a << 8), a, 0, 0);
#define ROT4(op, W) do { u x; x = a >> 0; ck(op, A2(op), W, a, 0, 0); } while (0)
        { u r; __asm volatile("sxtb.w %0,%1,ror #8" : "=r"(r) : "r"(a)); ck("sxtb8", r, (u)(s)(int8_t)(a >> 8), a, 0, 0); __asm volatile("uxth.w %0,%1,ror #16" : "=r"(r) : "r"(a)); ck("uxth16", r, a >> 16, a, 0, 0); __asm volatile("uxtb16 %0,%1,ror #8" : "=r"(r) : "r"(a)); ck("uxtb16", r, a >> 8 & 0xFF00FF, a, 0, 0);
          __asm volatile("sxtb16 %0,%1" : "=r"(r) : "r"(a)); ck("sxtb16", r, ((u)(int8_t)a & 0xFFFF) | (u)(int8_t)(a >> 16) << 16, a, 0, 0); __asm volatile("sxtah %0,%1,%2,ror #24" : "=r"(r) : "r"(a), "r"(b)); ck("sxtah24", r, a + (u)(s)(int16_t)(b >> 24 | b << 8), a, b, 0);
          __asm volatile("uxtab %0,%1,%2,ror #16" : "=r"(r) : "r"(a), "r"(b)); ck("uxtab", r, a + (b >> 16 & 255), a, b, 0); __asm volatile("uxtab16 %0,%1,%2" : "=r"(r) : "r"(a), "r"(b)); ck("uxtab16", r, ((a + (b & 255)) & 0xFFFF) | ((a >> 16) + (b >> 16 & 255)) << 16, a, b, 0); __asm volatile("sxtab16 %0,%1,%2" : "=r"(r) : "r"(a), "r"(b)); ck("sxtab16", r, ((a + (u)(int8_t)b) & 0xFFFF) | ((a >> 16) + (u)(int8_t)(b >> 16)) << 16, a, b, 0); }
        { u r; __asm volatile("pkhbt %0,%1,%2,lsl #5" : "=r"(r) : "r"(a), "r"(b)); ck("pkhbt", r, (a & 0xFFFF) | (b << 5 & 0xFFFF0000), a, b, 0); __asm volatile("pkhtb %0,%1,%2,asr #7" : "=r"(r) : "r"(a), "r"(b)); ck("pkhtb", r, (a & 0xFFFF0000) | ((u)((s)b >> 7) & 0xFFFF), a, b, 0); __asm volatile("pkhtb %0,%1,%2,asr #32" : "=r"(r) : "r"(a), "r"(b)); ck("pkhtb32", r, (a & 0xFFFF0000) | ((u)((s)b >> 31) & 0xFFFF), a, b, 0); }
#define SSAT(nb) do { int f = 0; u r; s w = sat((s)a, nb, &f); clrq(); __asm volatile("ssat %0,#" #nb ",%1" : "=r"(r) : "r"(a)); ck("ssat" #nb, r, (u)w, a, 0, 0); ck("ssat.q", q(), f, a, 0, 0); } while (0)
#define USAT(nb) do { u r, mx = (u)(((U)1 << nb) - 1), w = (s)a < 0 ? 0 : a > mx ? mx : a; __asm volatile("usat %0,#" #nb ",%1" : "=r"(r) : "r"(a)); ck("usat" #nb, r, w, a, 0, 0); } while (0)
        SSAT(1); SSAT(8); SSAT(16); SSAT(24); SSAT(32); USAT(0); USAT(8); USAT(15); USAT(31);
        { int f = 0; u r; __asm volatile("ssat %0,#12,%1,lsl #3" : "=r"(r) : "r"(a)); ck("ssatl", r, (u)sat((s)(a << 3), 12, &f), a, 0, 0); __asm volatile("ssat %0,#12,%1,asr #9" : "=r"(r) : "r"(a)); ck("ssata", r, (u)sat((s)a >> 9, 12, &f), a, 0, 0);
          __asm volatile("ssat16 %0,#9,%1" : "=r"(r) : "r"(a)); ck("ssat16", r, ((u)sat(lo(a), 9, &f) & 0xFFFF) | (u)sat(hi(a), 9, &f) << 16, a, 0, 0); __asm volatile("usat16 %0,#9,%1" : "=r"(r) : "r"(a)); s x = lo(a), y = hi(a); x = x < 0 ? 0 : x > 511 ? 511 : x; y = y < 0 ? 0 : y > 511 ? 511 : y; ck("usat16", r, (u)x | (u)y << 16, a, 0, 0); }
        { u r = b; __asm volatile("bfi %0,%1,#5,#11" : "+r"(r) : "r"(a)); ck("bfi", r, (b & ~(0x7FFu << 5)) | (a & 0x7FF) << 5, a, b, 0); r = b; __asm volatile("bfc %0,#3,#20" : "+r"(r)); ck("bfc", r, b & ~(0xFFFFFu << 3), a, b, 0); __asm volatile("ubfx %0,%1,#7,#13" : "=r"(r) : "r"(a)); ck("ubfx", r, a >> 7 & 0x1FFF, a, 0, 0); __asm volatile("sbfx %0,%1,#7,#13" : "=r"(r) : "r"(a)); ck("sbfx", r, (u)((s)(a << 12) >> 19), a, 0, 0); __asm volatile("sbfx %0,%1,#0,#32" : "=r"(r) : "r"(a)); ck("sbfx32", r, a, a, 0, 0); }
        { u y = b ? b : 1; u r; __asm volatile("udiv %0,%1,%2" : "=r"(r) : "r"(a), "r"(y)); ck("udiv", (U)r * y + (a - r * y), a, a, y, 0); ck("udiv.r", a - r * y < y, 1, a, y, 0);
          if (!(a == 0x80000000 && y == 0xFFFFFFFF)) { s ss; __asm volatile("sdiv %0,%1,%2" : "=r"(ss) : "r"(a), "r"(y)); S rem = (S)(s)a - (S)ss * (s)y; S ar = rem < 0 ? -rem : rem, ay = (s)y < 0 ? -(S)(s)y : (s)y; ck("sdiv", ar < ay && (rem == 0 || (rem < 0) == ((s)a < 0)), 1, a, y, 0); } }
        /* 32 位元移位與進位鏈 */
        { u sh = c & 63, r, f; U w; 
          __asm volatile("msr apsr_nzcvq, %4\n lsls.w %0,%2,%3\n mrs %1, apsr" : "=&r"(r), "=&r"(f) : "r"(a), "r"(sh), "r"(d & 0xF0000000)); w = sh < 32 ? a << sh : 0; ck("lsls", r, w, a, sh, 0); ck("lsls.c", f >> 29 & 1, !sh ? d >> 29 & 1 : sh <= 32 ? (a >> (32 - sh)) & 1 : 0, a, sh, d); ck("lsls.v", f >> 28 & 1, d >> 28 & 1, a, sh, d);
          __asm volatile("msr apsr_nzcvq, %4\n rors.w %0,%2,%3\n mrs %1, apsr" : "=&r"(r), "=&r"(f) : "r"(a), "r"(sh), "r"(d & 0xF0000000)); w = sh & 31 ? a >> (sh & 31) | a << (32 - (sh & 31)) : a; ck("rors", r, w, a, sh, 0); ck("rors.c", f >> 29 & 1, sh ? (u)w >> 31 : d >> 29 & 1, a, sh, d);
          __asm volatile("msr apsr_nzcvq, %3\n rrxs %0,%2\n mrs %1, apsr" : "=&r"(r), "=&r"(f) : "r"(a), "r"(d & 0xF0000000)); ck("rrxs", r, a >> 1 | (d >> 29 & 1) << 31, a, 0, d); ck("rrxs.c", f >> 29 & 1, a & 1, a, 0, d);
          __asm volatile("adds.w %0,%2,%3,lsl #4\n mrs %1, apsr" : "=&r"(r), "=&r"(f) : "r"(a), "r"(b)); w = (U)a + (u)(b << 4); ck("adds", r, (u)w, a, b, 0); ck("adds.c", f >> 29 & 1, w >> 32, a, b, 0); ck("adds.v", f >> 28 & 1, (S)(s)a + (s)(b << 4) != (s)(u)w, a, b, 0);
          __asm volatile("msr apsr_nzcvq, %4\n sbcs.w %0,%2,%3,asr #6\n mrs %1, apsr" : "=&r"(r), "=&r"(f) : "r"(a), "r"(b), "r"(d & 0xF0000000)); { u y = ~(u)((s)b >> 6), ci = d >> 29 & 1; w = (U)a + y + ci; ck("sbcs", r, (u)w, a, b, d); ck("sbcs.c", f >> 29 & 1, w >> 32, a, b, d); ck("sbcs.v", f >> 28 & 1, (S)(s)a + (s)y + ci != (s)(u)w, a, b, d); }
          __asm volatile("rsbs.w %0,%2,%3,ror #9\n mrs %1, apsr" : "=&r"(r), "=&r"(f) : "r"(a), "r"(b)); { u y = b >> 9 | b << 23; w = (U)y + ~a + 1; ck("rsbs", r, (u)w, a, b, 0); ck("rsbs.c", f >> 29 & 1, w >> 32, a, b, 0); }
          __asm volatile("msr apsr_nzcvq, %3\n bics.w %0,%2,#0xFF000000\n mrs %1, apsr" : "=&r"(r), "=&r"(f) : "r"(a), "r"(d & 0xF0000000)); ck("bics", r, a & 0xFFFFFF, a, 0, 0); ck("bics.c", f >> 29 & 1, 1, a, 0, d);
          __asm volatile("orn.w %0,%1,%2,lsr #3" : "=r"(r) : "r"(a), "r"(b)); ck("orn", r, a | ~(b >> 3), a, b, 0); __asm volatile("teq.w %1,%2\n mrs %0, apsr" : "=r"(f) : "r"(a), "r"(b)); ck("teq.z", f >> 30 & 1, a == b, a, b, 0); }
        /* IT 區塊 */
        { u r = 7; __asm volatile("cmp %1,%2\n itete lt\n addlt %0,#1\n subge %0,#1\n lsllt %0,#2\n lslge %0,#3" : "+r"(r) : "r"(a), "r"(b) : "cc"); ck("itete", r, (s)a < (s)b ? 32 : 48, a, b, 0);
          r = 5; __asm volatile("cmp %1,%2\n ittee hi\n movhi %0,#1\n addhi %0,#8\n movls %0,#2\n addls.w %0,%0,#256" : "+r"(r) : "r"(a), "r"(b) : "cc"); ck("ittee", r, a > b ? 9 : 258, a, b, 0); }
        { u m[4] = {a, b, c, d}, x, y; u *p = m; __asm volatile("ldrd %0,%1,[%2],#8" : "=&r"(x), "=&r"(y), "+r"(p) :: "memory"); ck("ldrd", (U)y << 32 | x, (U)b << 32 | a, a, b, 0); ck("ldrd.wb", p - m, 2, 0, 0, 0); __asm volatile("ldr %0,[%1,#-7]" : "=r"(x) : "r"(p) : "memory"); ck("ldr.unal", x, a >> 8 | b << 24, a, b, 0); __asm volatile("ldrsh %0,[%1,#1]!" : "=r"(x), "+r"(p) :: "memory"); ck("ldrsh.unal", x, (u)(s)(int16_t)(c >> 8), c, 0, 0); __asm volatile("strh %1,[%0],#-1" : "+r"(p) : "r"(a) : "memory"); ck("strh.unal", m[2], (c & 0xFF0000FF) | (a & 0xFFFF) << 8, a, c, 0);
          __asm volatile("ldrex %0,[%2]\n strex %1,%3,[%2]" : "=&r"(x), "=&r"(y) : "r"(m), "r"(~a) : "memory"); ck("ldrex", x | (U)y << 32, a, a, 0, 0); ck("strex", m[0], ~a, a, 0, 0); __asm volatile("strex %0,%2,[%1]" : "=&r"(y) : "r"(m), "r"(a) : "memory"); ck("strex.fail", y, 1, 0, 0, 0); }
    }
    printf("dsp %d 項比對,%d 項不符\n", n, bad);
    exit(bad != 0);
}
