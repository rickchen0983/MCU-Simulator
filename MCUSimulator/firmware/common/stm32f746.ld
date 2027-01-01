ENTRY(Reset_Handler)
/* F746 的 RAM 分成 DTCM (0x20000000,64K) 與 SRAM1+SRAM2 (0x20010000,256K)。
   ST 文件 AN4861 列出 LTDC 可讀取的記憶體不含 DTCM,所以變數一律放在 SRAM。 */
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
  ASSERT(_framebuffer_start >= 0x20010000 && _framebuffer_end <= 0x20050000, "framebuffer 必須放在 SRAM1/SRAM2,LTDC 才讀得到")

  _sidata = LOADADDR(.data);
  .data : { . = ALIGN(4); _sdata = .; *(.data*) . = ALIGN(4); _edata = .; } > RAM AT> FLASH
  .bss (NOLOAD) : { . = ALIGN(4); _sbss = .; *(.bss*) *(COMMON) . = ALIGN(4); _ebss = .; end = .; _end = .; } > RAM
}
