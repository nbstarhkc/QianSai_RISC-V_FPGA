#ifndef USB_GAMEPAD_H
#define USB_GAMEPAD_H

#include <stdint.h>

/* Autonomous receiver APB window in the Sapphire core clock domain. */
#define USB_GAMEPAD_BASE       0xf8100200u
#define USB_GAMEPAD_STATE      (USB_GAMEPAD_BASE + 0x80u)
#define USB_GAMEPAD_REPORTS    (USB_GAMEPAD_BASE + 0x84u)
#define USB_GAMEPAD_ERRORS     (USB_GAMEPAD_BASE + 0x88u)
#define USB_GAMEPAD_BUTTONS    (USB_GAMEPAD_BASE + 0x8cu)
#define USB_GAMEPAD_LEFT_AXIS  (USB_GAMEPAD_BASE + 0x90u)
#define USB_GAMEPAD_RIGHT_AXIS (USB_GAMEPAD_BASE + 0x94u)
#define USB_GAMEPAD_TRIGGERS   (USB_GAMEPAD_BASE + 0x98u)
#define USB_GAMEPAD_ID         (USB_GAMEPAD_BASE + 0xfcu)
#define USB_GAMEPAD_ID_VALUE   0x50414432u /* PAD2 */

#define USB_GAMEPAD_VALID      (1u << 0)
#define USB_GAMEPAD_LEFT       (1u << 1)
#define USB_GAMEPAD_RIGHT      (1u << 2)
#define USB_GAMEPAD_UP         (1u << 3)
#define USB_GAMEPAD_DOWN       (1u << 4)
#define USB_GAMEPAD_A_HELD     (1u << 5)

/* The upper half of STATE increments on every A rising edge. */
#define USB_GAMEPAD_A_COUNT(s)  ((uint16_t)((s) >> 16))
#define USB_GAMEPAD_AXIS_X(v)   ((int16_t)((v) & 0xffffu))
#define USB_GAMEPAD_AXIS_Y(v)   ((int16_t)((v) >> 16))

static inline uint32_t usb_gamepad_read(uint32_t address)
{
    return *(volatile uint32_t *)(uintptr_t)address;
}

static inline int usb_gamepad_present(void)
{
    return usb_gamepad_read(USB_GAMEPAD_ID) == USB_GAMEPAD_ID_VALUE;
}

/* Read once per frame. The APB snapshot is atomic; no USB wait is performed. */
static inline uint32_t usb_gamepad_state(void)
{
    return usb_gamepad_read(USB_GAMEPAD_STATE);
}

#endif
