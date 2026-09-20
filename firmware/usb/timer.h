#ifndef USB_BOARD_TIMER_H
#define USB_BOARD_TIMER_H
#include <stdint.h>
unsigned long timer_now(void);
void timer_sleep(int ms);
#endif
