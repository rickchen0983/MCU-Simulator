/* SDMMC1 的 POWER、CLKCR、CMD、DCTRL:寫入後要隔 3 個 SDMMCCLK 加 2 個 PCLK2 才能再寫 (RM0385),
 * 太快時硬體會忽略第二次寫入。時脈為 216 MHz、PCLK2 108 MHz、SDMMCCLK 48 MHz,間隔約 18 個 CPU 週期。 */
#include <stdint.h>
#include <stdio.h>
#define R(a) (*(volatile uint32_t *)(a))
#define RCC 0x40023800u
#define SD  0x40012C00u
static int bad, n;
static void ck(const char *s, uint32_t got, uint32_t want) { n++; if (got != want) { bad++; printf("%s got=%08lx want=%08lx\n", s, (unsigned long)got, (unsigned long)want); } }
static void wait(void) { for (volatile int i = 0; i < 50; i++) { } }

int main(void) {
    volatile uint32_t *dctrl = &R(SD + 0x2C), *clkcr = &R(SD + 4);
    R(RCC + 0x40) |= 1u << 28;                                      /* PWR:over-drive */
    R(0x40007000) |= 1u << 16; while (!(R(0x40007004) & 1u << 16)) { }
    R(0x40007000) |= 1u << 17; while (!(R(0x40007004) & 1u << 17)) { }
    R(RCC + 4) = 16u | 432u << 6 | 9u << 24;                        /* HSI 16 MHz → 216 MHz,PLLQ 48 MHz */
    R(RCC) |= 1u << 24; while (!(R(RCC) & 1u << 25)) { }
    R(0x40023C00) = 7u;
    R(RCC + 8) = 5u << 10 | 4u << 13 | 2u; while ((R(RCC + 8) & 12u) != 8u) { }
    R(RCC + 0x44) |= 1u << 11; (void)R(RCC + 0x44);

#ifdef GAP_OK                                                       /* 正確的寫法:不應該出現警告 */
    *dctrl = 0x90; wait(); ck("DCTRL 1", *dctrl, 0x90);
    *dctrl = 0xA0; wait(); ck("DCTRL 2", *dctrl, 0xA0);
    *dctrl = 0xA0; *dctrl = 0xA0; wait();                           /* 相同的值:忽略與否沒有差別 */
    *dctrl = 0x90; *clkcr = 0x76; ck("不同暫存器互不影響", *clkcr, 0x76);
    wait(); R(SD + 0x24) = 1; R(SD + 0x24) = 2; ck("DTIMER 沒有限制", R(SD + 0x24), 2);
#else
    *dctrl = 0x90; *dctrl = 0xA0; wait(); ck("DCTRL 太快", *dctrl, 0x90);
    *dctrl = 0xA0; wait(); ck("DCTRL 間隔後", *dctrl, 0xA0);
    *clkcr = 0x76; *clkcr = 0x10; wait(); ck("CLKCR 太快", *clkcr, 0x76);
#endif
    printf("%d 項,%d 項不符\n", n, bad);
    return bad;
}
