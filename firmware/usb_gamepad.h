#ifndef USB_GAMEPAD_H
#define USB_GAMEPAD_H

#include <stdint.h>

/* Autonomous receiver APB window in the Sapphire core clock domain.
   The standalone USB experiment used page 8'h02 (0xF8100200); in the shared
   SoC that page is the PER1 performance monitor, so this build decodes the
   gamepad on page 8'h04. Keep this in step with rtl/ddr3_example_top.v. */
#define USB_GAMEPAD_BASE       0xf8100400u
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

/* Raw Xbox-compatible button bitmap (register 0x8C). The receiver reports the
   standard 16-bit layout: D-pad, Start/Back, stick clicks, shoulders, then
   A/B/X/Y. Only the buttons the games actually use are named here. */
#define USB_GAMEPAD_BTN_START  (1u << 4)
#define USB_GAMEPAD_BTN_BACK   (1u << 5)
#define USB_GAMEPAD_BTN_LB     (1u << 8)
#define USB_GAMEPAD_BTN_RB     (1u << 9)
#define USB_GAMEPAD_BTN_A      (1u << 12)
#define USB_GAMEPAD_BTN_B      (1u << 13)
#define USB_GAMEPAD_BTN_X      (1u << 14)
#define USB_GAMEPAD_BTN_Y      (1u << 15)

/* The upper half of STATE increments on every A rising edge. */
#define USB_GAMEPAD_A_COUNT(s)  ((uint16_t)((s) >> 16))
#define USB_GAMEPAD_AXIS_X(v)   ((int16_t)((v) & 0xffffu))
#define USB_GAMEPAD_AXIS_Y(v)   ((int16_t)((v) >> 16))

/* Use the platform's register accessor when one is already in scope (the
   firmware and its host test models both define REG): on the board it is the
   same volatile load, and in the host model it maps the APB page into RAM. */
#ifdef REG
static inline uint32_t usb_gamepad_read(uint32_t address) { return REG(address); }
#else
static inline uint32_t usb_gamepad_read(uint32_t address)
{
    return *(volatile uint32_t *)(uintptr_t)address;
}
#endif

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
