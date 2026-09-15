OUTPUT_ARCH(riscv)
ENTRY(_start)
/* 应用中心菜单（GAME CENTER）的应用镜像。
   它被片上 loader 装到 DDR 0xC0000 —— 应用区 0x1000..0xB0000 之上、帧缓冲
   0x100000 之下那段 256 KiB 空闲区。放这里是为了让菜单能把游戏的 app 装回
   0x1000 再跳转，而不会覆盖掉正在执行的自己（栈仍是 0xB0000 向下）。 */
MEMORY { ddr (rwx) : ORIGIN = 0x000C0000, LENGTH = 0x00040000 }
SECTIONS {
 .init : { KEEP(*(.init)) } >ddr
 .text : { *(.text*) *(.rodata*) } >ddr
 .data : { *(.data*) *(.sdata*) } >ddr
 .bss : { . = ALIGN(4); __bss_start = .; *(.bss*) *(.sbss*) *(COMMON) . = ALIGN(4); __bss_end = .; } >ddr
 /DISCARD/ : { *(.comment) *(.eh_frame*) }
}
