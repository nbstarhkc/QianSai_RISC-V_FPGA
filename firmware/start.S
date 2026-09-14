.section .init
.global _start
_start:
  li sp, 0xf900fdc0
  csrw mie, zero
  csrw mstatus, zero
  la t0, trap
  csrw mtvec, t0
  /* The download trampoline/bootloader flushed old cache contents before entry. */
  la t0, __hot_load
  la t1, __hot_start
  la t2, __hot_end
1: bgeu t1,t2,2f
  lw t3,0(t0)
  sw t3,0(t1)
  addi t0,t0,4
  addi t1,t1,4
  j 1b
2:la t0, __data_load
  la t1, __data_start
  la t2, __data_end
3:bgeu t1,t2,4f
  lw t3,0(t0)
  sw t3,0(t1)
  addi t0,t0,4
  addi t1,t1,4
  j 3b
4:la t0, __bss_start
  la t1, __bss_end
5:bgeu t0,t1,6f
  sw zero,0(t0)
  addi t0,t0,4
  j 5b
6:la t0, __ddr_bss_start
  la t1, __ddr_bss_end
8:bgeu t0,t1,9f
  sw zero,0(t0)
  addi t0,t0,4
  j 8b
9:fence iorw,iorw
  .word 0x500f
  fence.i
  call main
7:j 7b
trap:
  li t0, 0xf900fe00
  li t1, 0xdead0001
  sw t1, 0(t0)
  csrr t1, mcause
  sw t1, 4(t0)
  csrr t1, mepc
  sw t1, 8(t0)
  csrr t1, mtval
  sw t1, 12(t0)
  j 7b
