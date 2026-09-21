/* JTAG runs phase 1 BEFORE writing DDR, so old dirty data cannot overwrite the
   replacement image. Phase 2 flushes debugger writes and invalidates I-cache. */
#include "../memory.h"
.section .text
.global _start
_start:
 csrw mie,zero
 csrw mstatus,zero
 fence iorw,iorw
 .word 0x500f
 fence.i
 li t0,MAILBOX_BASE
 li t1,0xcac40001
 sw t1,0(t0)
1:j 1b
.org 0x80
.global launch
launch:
 fence iorw,iorw
 .word 0x500f
 fence.i
 li t0,0x00800000
 jr t0
