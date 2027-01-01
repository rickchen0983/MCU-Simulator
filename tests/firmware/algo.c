/* 同一份程式分別以主機 GCC 與 ARM GCC 編譯,兩邊輸出必須逐字相同。
 * 涵蓋整數/64 位元運算、軟體浮點、遞迴、函式指標、位元與記憶體操作。 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint32_t seed = 0x12345678;
static uint32_t rnd(void) { seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5; return seed; }
static uint32_t h = 2166136261u;
static void mix(uint32_t v) { for (int i = 0; i < 4; i++) { h = (h ^ (v & 255)) * 16777619u; v >>= 8; } }
static void mix64(uint64_t v) { mix((uint32_t)v); mix((uint32_t)(v >> 32)); }
static int cmp(const void *a, const void *b) { int32_t x = *(const int32_t *)a, y = *(const int32_t *)b; return (x > y) - (x < y); }
static uint32_t fib(uint32_t n) { return n < 2 ? n : fib(n - 1) + fib(n - 2); }
static uint32_t ror(uint32_t x, int n) { return (x >> n) | (x << (32 - n)); }

static void sha_block(uint32_t *s, const uint8_t *p) {
    static uint32_t k[64]; static int init;
    if (!init) { /* 由質數立方根的小數部分產生常數 (整數二分法) */
        int c = 0;
        for (uint32_t n = 2; c < 64; n++) {
            int prime = 1;
            for (uint32_t i = 2; i * i <= n; i++) if (n % i == 0) { prime = 0; break; }
            if (!prime) continue;
            double x = n, r = x / 3;
            for (int i = 0; i < 60; i++) r = (2 * r + x / (r * r)) / 3;
            k[c++] = (uint32_t)((r - (uint32_t)r) * 4294967296.0);
        }
        init = 1;
    }
    uint32_t w[64], a[8];
    for (int i = 0; i < 16; i++) w[i] = (uint32_t)p[4*i] << 24 | p[4*i+1] << 16 | p[4*i+2] << 8 | p[4*i+3];
    for (int i = 16; i < 64; i++) w[i] = w[i-16] + w[i-7] + (ror(w[i-15],7)^ror(w[i-15],18)^(w[i-15]>>3)) + (ror(w[i-2],17)^ror(w[i-2],19)^(w[i-2]>>10));
    memcpy(a, s, 32);
    for (int i = 0; i < 64; i++) {
        uint32_t t1 = a[7] + (ror(a[4],6)^ror(a[4],11)^ror(a[4],25)) + ((a[4]&a[5])^(~a[4]&a[6])) + k[i] + w[i];
        uint32_t t2 = (ror(a[0],2)^ror(a[0],13)^ror(a[0],22)) + ((a[0]&a[1])^(a[0]&a[2])^(a[1]&a[2]));
        memmove(a + 1, a, 28); a[4] += t1; a[0] = t1 + t2;
    }
    for (int i = 0; i < 8; i++) s[i] += a[i];
}

int main(void) {
    for (int i = 0; i < 300; i++) {
        uint32_t a = rnd(), b = rnd() >> (rnd() & 31); int32_t sa = (int32_t)a, sb = (int32_t)b; if (!b) b = 1; if (!sb) sb = 7;
        mix(a / b); mix(a % b); mix((uint32_t)(sa / (sb == -1 ? 3 : sb))); mix(a * b); mix((uint32_t)(sa >> (b & 31))); mix(a << (b & 31));
        uint64_t x = ((uint64_t)a << 32) | rnd(), y = ((uint64_t)(rnd() >> (rnd() & 31)) << 16) | 1;
        mix64(x / y); mix64(x % y); mix64(x * y); mix64(x - y); mix64((uint64_t)((int64_t)x >> (b & 63))); mix64(x >> (a & 63)); mix64(x << (a & 63));
        mix((sa < sb) | (a < b) << 1 | ((int64_t)x < (int64_t)y) << 2 | (x < y) << 3);
        mix((uint32_t)(int8_t)a); mix((uint32_t)(int16_t)a); mix(__builtin_bswap32(a)); mix(__builtin_bswap16((uint16_t)a)); mix((uint32_t)__builtin_clz(b));
    }
    printf("int   %08lx\n", (unsigned long)h);
    for (int i = 0; i < 150; i++) {
        float f = (float)(int32_t)rnd() / 1000.0f, g = (float)(rnd() & 0xFFFF) + 0.5f; double d = (double)f * 3.25 + g;
        uint32_t u; uint64_t v; f = f / g + f * g - g; memcpy(&u, &f, 4); mix(u); d = d / 7.0 - f; memcpy(&v, &d, 8); mix64(v); mix((uint32_t)(int32_t)(f / 1e6f)); mix(f < g);
    }
    printf("float %08lx\n", (unsigned long)h);
    static int32_t arr[200];
    for (int i = 0; i < 200; i++) arr[i] = (int32_t)rnd();
    qsort(arr, 200, 4, cmp);
    for (int i = 0; i < 200; i++) mix((uint32_t)arr[i]);
    printf("sort  %08lx %ld %ld\n", (unsigned long)h, (long)arr[0], (long)arr[199]);
    printf("fib   %lu\n", (unsigned long)fib(16));
    uint32_t s[8] = {0x6a09e667,0xbb67ae85,0x3c6ef372,0xa54ff53a,0x510e527f,0x9b05688c,0x1f83d9ab,0x5be0cd19};
    uint8_t blk[64] = {'a','b','c',0x80}; blk[63] = 24;
    sha_block(s, blk);
    printf("sha   "); for (int i = 0; i < 8; i++) printf("%08lx", (unsigned long)s[i]); printf("\n");
    printf("fmt   %d %u %5d|%-5d|%05d %x %c %s\n", -123, 4000000000u, 42, 42, -42, 0xBEEF, 'Z', "ok");
    exit(0);
}
