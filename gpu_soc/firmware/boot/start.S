#include "../memory.h"
.section .init
.global _start
_start:
 li sp,BOOT_STACK_TOP
 csrw mie,zero
 csrw mstatus,zero
 la t0,trap
 csrw mtvec,t0
 la t0,__bss_start
 la t1,__bss_end
1:bgeu t0,t1,2f
 sw zero,0(t0)
 addi t0,t0,4
 j 1b
2:call boot_main
3:j 3b
trap:
 li t0,MAILBOX_BASE
 li t1,0xbad00001
 sw t1,0(t0)
 csrr t1,mcause
 sw t1,4(t0)
 csrr t1,mepc
 sw t1,8(t0)
 j 3b
