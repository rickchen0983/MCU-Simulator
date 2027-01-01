ENTRY(Reset_Handler)
/* F746 的 RAM 分成 DTCM (0x20000000,64K) 與 SRAM1+SRAM2 (0x20010000,256K)。
   變數與 framebuffer 放在 SRAM:
   - RM0385 (2.1.12、2.3) 說明 LTDC 兩者都能讀,但讀 DTCM 要繞經 CPU 的 AHBS 匯流排
   - AN4861 說明 framebuffer 的位置時,列出 SRAM1/SRAM2,沒有列出 DTCM
   - framebuffer 有 127.5K,DTCM 只有 64K,放不下 */
MEMORY {
  FLASH (rx)  : ORIGIN = 0x08000000, LENGTH = 1024K
  RAM   (rwx) : ORIGIN = 0x20010000, LENGTH = 256K
}
_estack = ORIGIN(RAM) + LENGTH(RAM);
SECTIONS {
  .isr_vector : { KEEP(*(.isr_vector)) } > FLASH
  .text : { *(.text*) *(.rodata*) KEEP(*(.init)) KEEP(*(.fini)) . = ALIGN(4); } > FLASH
  .ARM.exidx : { *(.ARM.exidx*) } > FLASH
  .init_array : { __preinit_array_start = .; __preinit_array_end = .; __init_array_start = .; KEEP(*(.init_array*)) __init_array_end = .; } > FLASH
  /* 螢幕的 framebuffer。不會自動清為 0,程式要先畫好背景再開啟 LTDC */
  .framebuffer (NOLOAD) : { . = ALIGN(64); _framebuffer_start = .; *(.framebuffer) _framebuffer_end = .; } > RAM
  ASSERT(_framebuffer_start >= 0x20010000 && _framebuffer_end <= 0x20050000, "framebuffer 必須完整放在 SRAM1/SRAM2 (0x20010000 ~ 0x2004FFFF)")

  _sidata = LOADADDR(.data);
  .data : { . = ALIGN(4); _sdata = .; *(.data*) . = ALIGN(4); _edata = .; } > RAM AT> FLASH
  .bss (NOLOAD) : { . = ALIGN(4); _sbss = .; *(.bss*) *(COMMON) . = ALIGN(4); _ebss = .; end = .; _end = .; } > RAM
}
