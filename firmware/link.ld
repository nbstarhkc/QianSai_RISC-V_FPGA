OUTPUT_ARCH(riscv)
ENTRY(_start)
/* Official Sapphire reset vector. Upper 1 KiB is reserved for stack/mailbox. */
MEMORY { ram (rwx) : ORIGIN = 0xF9000000, LENGTH = 3K }
SECTIONS {
 .init : { KEEP(*(.init)) } >ram
 .text : { *(.text*) *(.rodata*) } >ram
 .data : { *(.data*) *(.sdata*) } >ram
 .bss : { . = ALIGN(4); __bss_start = .; *(.bss*) *(.sbss*) *(COMMON) . = ALIGN(4); __bss_end = .; } >ram
 /DISCARD/ : { *(.comment) *(.eh_frame*) }
}
