#ifndef USB_GAMEPAD_H
#define USB_GAMEPAD_H

#include <stdint.h>

/* Autonomous receiver APB window in the Sapphire core clock domain.
   The standalone USB experiment used page 8'h02 (0xF8100200); in the shared
   SoC that page is the PER1 performance monitor, so this build decodes the
   gamepad on page 8'h04. Keep this in step with rtl/ddr3_example_top.v. */
#define USB_GAMEPAD_BASE       0xf8100400u
/* Five words, not seven: the device runs at 100% of its logic cells and the
   mailbox costs two flip-flops per bit. The left stick travels as its top byte
   - already the Q8 scale the games want - and the right stick keeps all 16 bits
   because the motion page needs that resolution. */
/* Verilog concatenation puts the LEFT operand in the high bits, and the RTL
   word is {game_state[23:0], reports[7:0]} - so the state/flags sit in bits
   31:8 and the report counter in 7:0, the reverse of the natural reading. */
#define USB_GAMEPAD_STATE      (USB_GAMEPAD_BASE + 0x80u)  /* reports low, game_state high */
#define USB_GAMEPAD_BUTTONS    (USB_GAMEPAD_BASE + 0x84u)  /* buttons, RT, errors */
#define USB_GAMEPAD_LEFT_AXIS  (USB_GAMEPAD_BASE + 0x88u)  /* LY, LX (signed Q7), then RY */
#define USB_GAMEPAD_RIGHT_AXIS (USB_GAMEPAD_BASE + 0x8cu)  /* RX, out_fail, out_ok */
#define USB_GAMEPAD_LINK       USB_GAMEPAD_BUTTONS         /* errors live here */
#define USB_GAMEPAD_RUMBLE     (USB_GAMEPAD_BASE + 0xb0u)  /* write {right,left} */
#define USB_GAMEPAD_RUMBLE_CMD (USB_GAMEPAD_BASE + 0xb4u)  /* write {pid,ep,data1} */
#define USB_GAMEPAD_TRIGGERS   USB_GAMEPAD_BUTTONS         /* same word */
#define USB_GAMEPAD_ID         (USB_GAMEPAD_BASE + 0xfcu)
#define USB_GAMEPAD_ID_VALUE   0x50414432u /* PAD2 */

/* Host-to-device path. A single store to RUMBLE arms one transfer: the engine
   owns the endpoint, the PID and the eight-byte report template, so the write
   carries only the two motor strengths. At most one packet goes out between
   polls, and only while the link is up. */
#define USB_GAMEPAD_RUMBLE_CMD_PACK(pid,ep,data1) \
  ((uint32_t)(pid)|(((uint32_t)(ep)&0xfu)<<8)|(((uint32_t)(data1)&1u)<<12))
#define USB_GAMEPAD_RUMBLE_LEVEL(right,left) \
  ((uint32_t)(uint8_t)(left)|(((uint32_t)(uint8_t)(right))<<8))

/* Field helpers. The left stick travels as its top byte, which is already the Q8
   scale the games use. There is no LT field: nothing on the board reads the left
   trigger, and every bit of this mailbox costs two flip-flops on a device that
   has run out of cells. */
#define USB_GAMEPAD_RT(v)    ((uint8_t)(((v) >> 16) & 0xffu))  /* word is {errors, rt, buttons} */
#define USB_GAMEPAD_LX8(v)   ((int8_t)(((v) >> 16) & 0xffu))   /* signed, Q8 */
#define USB_GAMEPAD_LY8(v)   ((int8_t)(((v) >> 24) & 0xffu))
/* Both counters are 8 bits: at ~500 reports/s they wrap in half a second, which
   is fine for a liveness signal as long as consumers compare modulo 256. */
#define USB_GAMEPAD_STATE_REPORTS(v) ((uint8_t)((v) & 0xffu))
#define USB_GAMEPAD_LINK_ERRORS(v)   ((uint8_t)(((v) >> 24) & 0xffu))
/* Completed host-to-device transfers, top half of the right-axis word: out_ok
   non-zero is proof a packet left the port; out_fail counts packets the device
   refused, so "no vibration" now says which half failed. */
#define USB_GAMEPAD_OUT_OK(v)   ((uint8_t)(((v) >> 24) & 0xffu))
#define USB_GAMEPAD_OUT_FAIL(v) ((uint8_t)(((v) >> 16) & 0xffu))

#define USB_GAMEPAD_VALID      (1u << 8)
#define USB_GAMEPAD_LEFT       (1u << 9)
#define USB_GAMEPAD_RIGHT      (1u << 10)
#define USB_GAMEPAD_UP         (1u << 11)
#define USB_GAMEPAD_DOWN       (1u << 12)
#define USB_GAMEPAD_A_HELD     (1u << 13)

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
#define USB_GAMEPAD_A_COUNT(s)  ((uint8_t)(((s) >> 24) & 0xffu))
/* X has a 2-bit tap counter in the two spare game_state bits (s[15:14]); the
   software renderer can run at a few fps, so a tap must survive one long frame. */
#define USB_GAMEPAD_X_COUNT(s)  ((uint8_t)(((s) >> 14) & 0x3u))
/* The right-axis word carries a single 16-bit axis, so only X has a macro. */
#define USB_GAMEPAD_AXIS_X(v)   ((int16_t)((v) & 0xffffu))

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

/* Only the rumble registers in this window accept a store; every other offset
   is read-only and returns the snapshot. */
#ifdef REG
static inline void usb_gamepad_write(uint32_t address, uint32_t value) { REG(address) = value; }
#else
static inline void usb_gamepad_write(uint32_t address, uint32_t value)
{
    *(volatile uint32_t *)(uintptr_t)address = value;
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
