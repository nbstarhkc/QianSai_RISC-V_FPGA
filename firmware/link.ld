OUTPUT_ARCH(riscv)
ENTRY(_start)
/* Official Sapphire reset vector. Top 512 B of RAM reserved for the debug
   mailbox (0xF901FE00); the stack grows downward from just below it. */
MEMORY { ram (rwx) : ORIGIN = 0xF9000000, LENGTH = 128K }
SECTIONS {
 .init : { KEEP(*(.init)) } >ram
 .text : { *(.text*) *(.rodata*) } >ram
 .data : { *(.data*) *(.sdata*) } >ram
 .bss : { . = ALIGN(4); __bss_start = .; *(.bss*) *(.sbss*) *(COMMON) . = ALIGN(4); __bss_end = .; } >ram
 /DISCARD/ : { *(.comment) *(.eh_frame*) }
}
