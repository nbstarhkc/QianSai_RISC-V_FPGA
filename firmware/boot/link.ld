OUTPUT_ARCH(riscv)
ENTRY(_start)
MEMORY { boot (rwx) : ORIGIN = 0xf9000000, LENGTH = 3K }
SECTIONS {
 .init : { KEEP(*(.init)) } >boot
 .text : { *(.text*) *(.rodata*) } >boot
 .data : { *(.data*) *(.sdata*) } >boot
 .bss (NOLOAD) : { . = ALIGN(4); __bss_start = .; *(.bss*) *(.sbss*) . = ALIGN(4); __bss_end = .; } >boot
 /DISCARD/ : { *(.comment .eh_frame .riscv.attributes) }
}
