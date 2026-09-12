.section .init
.global _start
_start:
  /* DDR-resident application: code at 0x1000, stack just below the frame
     buffers at 0x00100000. The on-chip mailbox stays at 0xf9000e00. */
  li sp, 0x000b0000
  li t0, 0xf9000e00
  li t1, 0x12340000
  sw t1, 0(t0)
  csrw mie, zero
  csrw mstatus, zero
  la t0, trap
  csrw mtvec, t0
  la t0, __bss_start
  la t1, __bss_end
1: bgeu t0, t1, 2f
  sw zero, 0(t0)
  addi t0, t0, 4
  j 1b
2: li a0, 1          /* first argument of main(argc): 1 = hard reset */
  call main
3: j 3b
trap:
  li t0, 0xf9000e00
  li t1, 0xdead0001
  sw t1, 0(t0)
  csrr t1, mcause
  sw t1, 4(t0)
  csrr t1, mepc
  sw t1, 8(t0)
  csrr t1, mtval
  sw t1, 12(t0)
  j 3b
