/* 速度測試:CRC、矩陣、排序、記憶體複製的混合負載,約 1 億道指令 */
#include <stdint.h>
#include <string.h>
static uint8_t buf[1024], dst[1024]; static int32_t a[12][12], b[12][12], c[12][12]; static uint16_t s[128];
volatile uint32_t out;
int main(void) {
    uint32_t h = 1, x = 12345;
    for (int n = 0; n < 700; n++) {
        for (int i = 0; i < 1024; i++) { x = x * 1103515245 + 12345; buf[i] = (uint8_t)(x >> 16); }
        memcpy(dst, buf, 1024);
        for (int i = 0; i < 1024; i++) { h ^= dst[i]; for (int k = 0; k < 8; k++) h = h >> 1 ^ (h & 1 ? 0xEDB88320 : 0); }
        for (int i = 0; i < 144; i++) { a[i / 12][i % 12] = buf[i]; b[i / 12][i % 12] = buf[i + 200]; }
        for (int i = 0; i < 12; i++) for (int j = 0; j < 12; j++) { int32_t t = 0; for (int k = 0; k < 12; k++) t += a[i][k] * b[k][j]; c[i][j] = t; }
        for (int i = 0; i < 128; i++) s[i] = (uint16_t)(buf[i * 2] << 8 | buf[i * 2 + 1]);
        for (int i = 1; i < 128; i++) { uint16_t v = s[i]; int j = i; for (; j && s[j - 1] > v; j--) s[j] = s[j - 1]; s[j] = v; }
        h += (uint32_t)c[3][4] + s[64];
    }
    out = h;
    __asm volatile("mov r0, #0x18\n ldr r1, =0x20026\n bkpt 0xAB" ::: "r0", "r1");
    for (;;) {}
}
