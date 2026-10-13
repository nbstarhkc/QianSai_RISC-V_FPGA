/* exp_start.S — tiny crt0 for the OCR-resident latency-probe firmware.
   Everything (code, data, stack) lives in OCR; no DDR access except the
   explicit measurement loads. */
    .section .text
    .globl _start
_start:
    li      sp, 0xF9007000
    call    main
1:  j       1b
