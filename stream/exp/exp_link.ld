/* exp branch: everything OCR-resident. No DDR sections at all. */
OUTPUT_ARCH(riscv)
ENTRY(_start)
MEMORY
{
  OCR (rxw) : ORIGIN = 0xF9002000, LENGTH = 28K
}
SECTIONS
{
  .text : { *(.text*) *(.rodata*) } > OCR
  .data : { *(.data*) *(.sdata*) } > OCR
  .bss  : { *(.sbss*) *(.bss*) *(COMMON) } > OCR
  . = ALIGN(4);
}
