OUTPUT_ARCH(riscv)
ENTRY(_start)
/* Application image for DDR execution. 0x1000 is the official SaxonSoc user
   software base (SYSTEM_DDR_BMB). The region stops below 0x00100000, which is
   where the frame buffers live; the stack starts at 0x000b0000 and grows down. */
/* 0xA1000..0xB0000 之间原本空着 61 KB（栈从 0xB0000 向下长），
   应用涨到约 660 KB 后 0xA0000 装不下 —— 扩 16 KB，仍给栈留 44 KB。 */
MEMORY { ddr (rwx) : ORIGIN = 0x00001000, LENGTH = 0x000A6000 }
SECTIONS {
 .init : { KEEP(*(.init)) } >ddr
 .text : { *(.text*) *(.rodata*) } >ddr
 .data : { *(.data*) *(.sdata*) } >ddr
 .bss : { . = ALIGN(4); __bss_start = .; *(.bss*) *(.sbss*) *(COMMON) . = ALIGN(4); __bss_end = .; } >ddr
 /DISCARD/ : { *(.comment) *(.eh_frame*) }
}
