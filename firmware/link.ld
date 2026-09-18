OUTPUT_ARCH(riscv)
ENTRY(_start)
/* Application image lives in DDR. Only explicitly selected hot code and mutable
   working state occupy OCR. Flash stores the same contiguous load image. */
MEMORY {
 ddr (rwx) : ORIGIN = 0x00800000, LENGTH = 5M
 hot (rwx) : ORIGIN = 0xF9002000, LENGTH = 44K
}
SECTIONS {
 .init : { KEEP(*(.init)) } >ddr
 .cold : { *(.text.ddr .text.ddr.*) } >ddr
 /* Place hot functions BEFORE the generic .text wildcard. Their load addresses
    follow .init in DDR; start.S copies them to their OCR execution addresses. */
 .hot : {
  . = ALIGN(4); __hot_start = .;
  *hw.o(.text .text.*) *game.o(.text .text.*) *render.o(.text .text.*)
  *runtime.o(.text .text.*)
  /* tile.o moved to DDR to free hot SRAM: *tile.o(.text .text.*) */
  *(.text.hot .text.hot.*)
  . = ALIGN(4); __hot_end = .;
 } >hot AT>ddr
 __hot_load = LOADADDR(.hot);
 .text : { *(.text .text.*) *(.rodata .rodata.*) . = ALIGN(4); } >ddr
 .data : {
  . = ALIGN(4); __data_start = .; *(.data .data.* .sdata .sdata.*)
  . = ALIGN(4); __data_end = .;
 } >hot AT>ddr
 __data_load = LOADADDR(.data);
 .bss (NOLOAD) : {
  . = ALIGN(4); __bss_start = .; *(.bss .bss.* .sbss .sbss.*) *(COMMON)
  . = ALIGN(4); __bss_end = .;
 } >hot
 .ddr_bss (NOLOAD) : {
  . = ALIGN(16); __ddr_bss_start = .; *(.ddr_bss .ddr_bss.*)
  . = ALIGN(16); __ddr_bss_end = .;
 } >ddr
 __stack_top = 0xf900fdc0;
 ASSERT(__bss_end <= 0xf900d000, "hot code/data exceed 44 KiB; move cold code/data to DDR")
 /DISCARD/ : { *(.comment .eh_frame .riscv.attributes) }
}
