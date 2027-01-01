/* ARMv7E-M 例外、優先權、FPU 堆疊、特權與錯誤處理的自我檢查。預期值取自 ARMv7-M 架構參考手冊。 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#define R(a) (*(volatile uint32_t *)(a))
#define B8(a) (*(volatile uint8_t *)(a))
static int bad, n;
static void ck(const char *s, uint32_t got, uint32_t want) { n++; if (got != want) { bad++; printf("%s got=%08lx want=%08lx\n", s, (unsigned long)got, (unsigned long)want); } }
static volatile uint32_t order[16], no, excret, frame[8], skip, seenCfsr, seenBfar, hard;
static void mark(uint32_t x) { order[no++ & 15] = x; }
#define PEND(i) (R(0xE000E200 + (i) / 32 * 4) = 1u << (i) % 32)
#define PRI(i, p) (B8(0xE000E400 + (i)) = (uint8_t)((p) << 4))
static volatile int mode;
void IRQ_Dispatch(void) {
    uint32_t i; __asm volatile("mrs %0, ipsr" : "=r"(i)); i -= 16;
    mark(i);
    if (mode == 1 && i == 10) { PEND(11); __asm volatile("dsb\n isb"); mark(100); }        /* 11 較高優先:應立即搶占 */
    if (mode == 2 && i == 10) { __asm volatile("vmov.f32 s0,#31.0\n vmov.f32 s5,#30.0\n vmov.f32 s16,s16" ::: "s0", "s5"); }
}
__attribute__((naked)) void SVC_Handler(void) { __asm volatile("tst lr,#4\n ite eq\n mrseq r0,msp\n mrsne r0,psp\n mov r1,lr\n b svc_c"); }
__attribute__((used)) void svc_c(uint32_t *f, uint32_t lr) {
    excret = lr; for (int i = 0; i < 8; i++) frame[i] = f[i];
    switch (((uint8_t *)f[6])[-2]) { case 0: f[0] = f[0] + f[1]; break; case 1: { uint32_t c; __asm volatile("mrs %0,control\n bic %0,%0,#1\n msr control,%0\n isb" : "=r"(c)); } }
}
__attribute__((naked)) void UsageFault_Handler(void) { __asm volatile("tst lr,#4\n ite eq\n mrseq r0,msp\n mrsne r0,psp\n b fault_c"); }
__attribute__((naked)) void BusFault_Handler(void) { __asm volatile("tst lr,#4\n ite eq\n mrseq r0,msp\n mrsne r0,psp\n b fault_c"); }
__attribute__((naked)) void HardFault_Handler(void) { __asm volatile("mrs r0,msp\n b hard_c"); }
__attribute__((used)) void fault_c(uint32_t *f) { seenCfsr = R(0xE000ED28); seenBfar = R(0xE000ED38); R(0xE000ED28) = seenCfsr; f[6] += skip; f[7] &= ~0x0600FC00u; }
__attribute__((used)) void hard_c(uint32_t *f) { hard = R(0xE000ED2C); R(0xE000ED2C) = hard; seenCfsr = R(0xE000ED28); R(0xE000ED28) = seenCfsr; f[6] += skip; }
static uint32_t stack2[256];
static void user(void) {                                                                     /* 以 PSP、非特權執行 */
    uint32_t r; __asm volatile("mrs %0,control" : "=r"(r)); ck("user control", r & 3, 3);
    __asm volatile("cpsid i\n mrs %0,primask" : "=r"(r)); ck("非特權 cpsid 無效", r, 0);
    { register uint32_t a __asm("r0") = 5, b __asm("r1") = 6; __asm volatile("svc 0" : "+r"(a) : "r"(b) : "memory"); ck("svc r0", a, 11); }
    ck("excret psp", excret | 0x10, 0xFFFFFFFD);
    skip = 2; seenCfsr = 0; __asm volatile("ldr r0,=0xE000ED08\n .short 0x6800" ::: "r0"); ck("非特權讀 SCB → BusFault", seenCfsr >> 8 & 0xFF, 0x82); ck("BFAR", seenBfar, 0xE000ED08);
    __asm volatile("svc 1");
}
int main(void) {
    R(0xE000ED24) |= 7 << 16;                                   /* 啟用 Usage/Bus/MemManage */
    for (int i = 0; i < 96; i += 32) R(0xE000E100 + i / 8) = ~0u;
    R(0xE000ED0C) = 0x05FA0300;                                 /* 16 級搶占 */
    /* 同時待處理:依優先權,再依編號 */
    PRI(8, 5); PRI(9, 3); PRI(20, 3); PRI(40, 1);
    __asm volatile("cpsid i"); PEND(8); PEND(20); PEND(9); PEND(40); __asm volatile("cpsie i\n isb");
    ck("order n", no, 4); ck("o0", order[0], 40); ck("o1", order[1], 9); ck("o2", order[2], 20); ck("o3", order[3], 8);
    /* 巢狀搶占 */
    no = 0; mode = 1; PRI(10, 6); PRI(11, 2); PEND(10); __asm volatile("dsb\n isb"); ck("nest0", order[0], 10); ck("nest1", order[1], 11); ck("nest2", order[2], 100);
    /* 子優先權不搶占:分組 5 → 2 位搶占、2 位子優先 */
    no = 0; R(0xE000ED0C) = 0x05FA0500; PRI(10, 6); PRI(11, 5); PEND(10); __asm volatile("dsb\n isb"); ck("sub0", order[0], 10); ck("sub1", order[1], 100); ck("sub2", order[2], 11); R(0xE000ED0C) = 0x05FA0300; mode = 0;
    /* BASEPRI 遮蔽同級以下 */
    no = 0; PRI(10, 6); PRI(11, 2); __asm volatile("msr basepri,%0\n isb" :: "r"(0x50)); PEND(10); PEND(11); __asm volatile("dsb\n isb"); ck("basepri", no, 1); ck("basepri irq", order[0], 11);
    { uint32_t v; __asm volatile("msr basepri_max,%1\n mrs %0,basepri" : "=r"(v) : "r"(0x80)); ck("basepri_max 不放寬", v, 0x50); __asm volatile("msr basepri_max,%1\n mrs %0,basepri" : "=r"(v) : "r"(0x20)); ck("basepri_max 收緊", v, 0x20); }
    __asm volatile("msr basepri,%0\n isb" :: "r"(0)); ck("解除後執行", order[1], 10);
    /* FPU 情境:中斷處理改寫 s0/s5 後必須還原 */
    { float a, b; uint32_t c; mode = 2; __asm volatile("vmov.f32 s0,#1.5\n vmov.f32 s5,#2.5\n str %3,[%4]\n dsb\n isb\n nop\n vmov %0,s0\n vmov %1,s5\n mrs %2,control" : "=r"(a), "=r"(b), "=r"(c) : "r"(1u << 10), "r"(0xE000E200) : "s0", "s5", "memory"); mode = 0;
      ck("fp s0", *(uint32_t *)&a, 0x3FC00000); ck("fp s5", *(uint32_t *)&b, 0x40200000); ck("FPCA", c >> 2 & 1, 1); }
    { __asm volatile("svc 0" ::: "r0", "memory"); ck("excret 含 FP", excret, 0xFFFFFFE9); __asm volatile("mrs r0,control\n bic r0,#4\n msr control,r0\n isb\n svc 0" ::: "r0", "memory"); ck("excret 無 FP", excret, 0xFFFFFFF9); }
    /* 錯誤種類 */
#define FAULT(name, sk, code, bits) do { skip = sk; seenCfsr = 0; __asm volatile(code ::: "r0", "r1", "r2", "memory"); ck(name, seenCfsr, bits); } while (0)
    FAULT("udf", 2, "udf #0", 1u << 16); FAULT("udf.w", 4, "udf.w #0", 1u << 16);
    R(0xE000ED14) |= 0x18;
    FAULT("div0", 4, "movs r0,#1\n movs r1,#0\n udiv r2,r0,r1", 1u << 25); FAULT("unaligned", 4, "ldr r0,=0x20000001\n ldr.w r1,[r0]", 1u << 24);
    R(0xE000ED14) &= ~0x18u;
    { uint32_t q; __asm volatile("udiv %0,%1,%2" : "=r"(q) : "r"(7), "r"(0)); ck("udiv/0 = 0", q, 0); }
    FAULT("ldrd unaligned", 4, "ldr r0,=0x20000002\n ldrd r1,r2,[r0]", 1u << 24);
    skip = 2; seenCfsr = 0; __asm volatile("ldr r0,=0x60000000\n .short 0x6800" ::: "r0"); ck("busfault", seenCfsr, 0x8200); ck("bfar", seenBfar, 0x60000000);
    { uint32_t s = R(0xE000ED88); R(0xE000ED88) = 0; __asm volatile("dsb\n isb"); skip = 4; seenCfsr = 0; __asm volatile("vmov.f32 s0,#1.0"); uint32_t c = seenCfsr; R(0xE000ED88) = s; __asm volatile("dsb\n isb"); ck("NOCP", c, 1u << 19); }
    R(0xE000ED24) &= ~(7u << 16); skip = 2; hard = 0; __asm volatile("udf #0"); ck("未啟用 → HardFault FORCED", hard, 1u << 30); ck("HF cfsr", seenCfsr, 1u << 16); R(0xE000ED24) |= 7 << 16;
    /* 非特權 + PSP */
    __asm volatile("msr psp,%0\n mrs r0,control\n orr r0,#3\n msr control,r0\n isb\n blx %1\n mrs r0,control\n bic r0,#2\n msr control,r0\n isb" :: "r"(stack2 + 256), "r"(user) : "r0", "r1", "r2", "r3", "r12", "lr", "cc", "memory", "s0", "s1", "s2", "s3", "s4", "s5", "s6", "s7", "s8", "s9", "s10", "s11", "s12", "s13", "s14", "s15");
    { uint32_t c; __asm volatile("mrs %0,control" : "=r"(c)); ck("回到 MSP 特權", c & 3, 0); }
#ifdef L4
    { static volatile uint32_t w; w = 0; uint32_t a = 0x22000000 + ((uint32_t)&w - 0x20000000) * 32 + 9 * 4; R(a) = 1; ck("bit-band 寫", w, 1u << 9); ck("bit-band 讀", R(a), 1); R(a) = 0; ck("bit-band 清", w, 0); }
#endif
    /* DWT 週期計數與 VTOR */
    R(0xE000EDFC) |= 1 << 24; R(0xE0001FB0) = 0xC5ACCE55; R(0xE0001000) |= 1; { uint32_t a = R(0xE0001004); for (volatile int i = 0; i < 100; i++) {} uint32_t d = R(0xE0001004) - a; ck("DWT", d > 200 && d < 5000, 1); }
    { static uint32_t vt[128] __attribute__((aligned(512))); for (int i = 0; i < 114; i++) vt[i] = R(0x08000000 + i * 4); R(0xE000ED08) = (uint32_t)vt; no = 0; PEND(30); __asm volatile("dsb\n isb"); ck("VTOR", order[0], 30); }
    printf("sys %d 項檢查,%d 項不符\n", n, bad);
    exit(bad != 0);
}
