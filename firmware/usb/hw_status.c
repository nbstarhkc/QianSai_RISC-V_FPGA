#include <stdint.h>
#include <stdio.h>
#include "soc.h"
#include "timer.h"
#define REG(a) (*(volatile uint32_t *)(uintptr_t)(a))
#define BASE 0xf8100200u
int main(void) {
    REG(SYSTEM_UART_0_IO_CTRL+8)=107; REG(SYSTEM_UART_0_IO_CTRL+12)=7;
    printf("PAD HARDWARE TEST id=%08x\n",(unsigned)REG(BASE+0xfc));
    if(REG(BASE+0xfc)!=0x50414432u) for(;;) {}
    for(;;) {
        uint32_t state=REG(BASE+0x80), left=REG(BASE+0x90),right=REG(BASE+0x94),triggers=REG(BASE+0x98);
        printf("PAD HW valid=%u state=%u Acount=%u dir=%02x reports=%u errors=%u buttons=%04x LX=%d LY=%d RX=%d RY=%d LT=%u RT=%u\n",
            (unsigned)(state&1), (unsigned)((state>>8)&255), (unsigned)(state>>16), (unsigned)(state&63),
            (unsigned)REG(BASE+0x84),(unsigned)REG(BASE+0x88),(unsigned)REG(BASE+0x8c),
            (int)(int16_t)left,(int)(int16_t)(left>>16),(int)(int16_t)right,(int)(int16_t)(right>>16),
            (unsigned)((triggers>>8)&255),(unsigned)(triggers&255));
        timer_sleep(500);
    }
}
