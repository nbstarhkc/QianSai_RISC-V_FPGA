#define GC_TEST_COMMON
#include "gc_host.h"
#include "../game_center/firmware/gc_common.c"

static GcInput poll_bytes(const unsigned char *s, size_t n) {
  host_uart = s; host_uart_left = n;
  GcInput in = gc_poll();
  assert(!host_uart_left);
  return in;
}
int main(void) {
  gc_reset_input();
  GcInput in = poll_bytes((const unsigned char *)"*", 1);
  assert(!in.pad);
  unsigned char state = GC_RIGHT | GC_UP | GC_A;
  in = poll_bytes(&state, 1);
  assert(in.pad == state && in.rise == state);
  for (int i = 0; i < 120; i++) {
    in = poll_bytes(0, 0);
    assert(in.pad == state && !in.rise);
  }
  const unsigned char release[] = {'*', 0};
  in = poll_bytes(release, sizeof(release)); assert(!in.pad && !in.rise);
  const unsigned char transitions[] = {'*', 1, '*', 2};
  in = poll_bytes(transitions, sizeof(transitions)); assert(in.pad == GC_RIGHT);
  in = poll_bytes(release, sizeof(release)); assert(!in.pad);
  in = poll_bytes((const unsigned char *)"f", 1); assert(in.pad == GC_A && in.rise == GC_A);
  in = poll_bytes(0, 0); assert(!in.pad);
  /* Board keys are no longer an input source (user request: PC keyboard and
     gamepad only), so the raw GPIO must not move the pad. */
  host_gpio = ~5u;
  in = poll_bytes(0, 0); assert(!in.pad && !in.rise);
  host_gpio = ~0u;
  in = poll_bytes((const unsigned char *)"qP%", 3); assert(in.back && in.grab && in.hold);
  gc_reset_input(); assert(!gc_poll().pad);
  /* Autonomous USB gamepad: the page is only believed when it identifies
     itself, A uses the hardware edge counter, and release clears held bits. */
  in = poll_bytes(0, 0);
  REG(USB_GAMEPAD_ID) = USB_GAMEPAD_ID_VALUE;
  REG(USB_GAMEPAD_STATE) = USB_GAMEPAD_VALID | USB_GAMEPAD_RIGHT | USB_GAMEPAD_A_HELD;
  in = poll_bytes(0, 0); assert(in.pad == (GC_RIGHT | GC_A) && in.rise == (GC_RIGHT | GC_A));
  in = poll_bytes(0, 0); assert(in.pad == (GC_RIGHT | GC_A) && !in.rise);
  REG(USB_GAMEPAD_STATE) = USB_GAMEPAD_VALID | (1u << 24);
  in = poll_bytes(0, 0); assert(!in.pad && in.rise == GC_A);
  in = poll_bytes(0, 0); assert(!in.pad && !in.rise);
  REG(USB_GAMEPAD_STATE) = USB_GAMEPAD_VALID | USB_GAMEPAD_LEFT | (1u << 24);
  in = poll_bytes(0, 0); assert(in.pad == GC_LEFT && in.rise == GC_LEFT);
  REG(USB_GAMEPAD_STATE) = 0;                      /* receiver unplugged */
  in = poll_bytes(0, 0); assert(!in.pad && !in.rise);
  /* Re-enumeration restarts the hardware counter at zero: reconnecting must
     latch the new value instead of turning the reset into a confirmation. */
  REG(USB_GAMEPAD_STATE) = USB_GAMEPAD_VALID | USB_GAMEPAD_UP;
  in = poll_bytes(0, 0); assert(in.pad == GC_UP && in.rise == GC_UP);
  in = poll_bytes(0, 0); assert(in.pad == GC_UP && !in.rise);
  REG(USB_GAMEPAD_ID) = 0;                         /* old FPGA / no interface */
  REG(USB_GAMEPAD_STATE) = USB_GAMEPAD_VALID | USB_GAMEPAD_LEFT | (7u << 24);
  in = poll_bytes(0, 0); assert(!in.pad && !in.rise);
  /* X is distinct from B; held X never repeats the renderer toggle. */
  REG(USB_GAMEPAD_ID) = USB_GAMEPAD_ID_VALUE;
  REG(USB_GAMEPAD_STATE) = USB_GAMEPAD_VALID | USB_GAMEPAD_A_HELD;
  REG(USB_GAMEPAD_BUTTONS) = USB_GAMEPAD_BTN_B;
  in = poll_bytes(0, 0); assert(in.pad == (GC_A | GC_B) && (in.rise & GC_B));
  in = poll_bytes(0, 0); assert(in.pad == (GC_A | GC_B) && !(in.rise & GC_B));
  REG(USB_GAMEPAD_BUTTONS) = USB_GAMEPAD_BTN_X;
  in = poll_bytes(0, 0); assert(in.pad == (GC_A | GC_X) && (in.rise & GC_X) && !(in.pad & GC_B) && !in.back);
  in = poll_bytes(0, 0); assert((in.pad & GC_X) && !(in.rise & GC_X));
  REG(USB_GAMEPAD_BUTTONS) = USB_GAMEPAD_BTN_START;
  in = poll_bytes(0, 0); assert(in.back && !(in.pad & GC_B));
  in = poll_bytes(0, 0); assert(!in.back);          /* held Start must not repeat */
  REG(USB_GAMEPAD_BUTTONS) = 0;
  in = poll_bytes(0, 0); assert(!in.back && !(in.pad & GC_B));
  REG(USB_GAMEPAD_BUTTONS) = USB_GAMEPAD_BTN_BACK;
  in = poll_bytes(0, 0); assert(in.back);
  REG(USB_GAMEPAD_BUTTONS) = 0;
  in = poll_bytes(0, 0); assert(!in.back);
  /* Analogue left stick: 0x90 is LY:LX, screen y grows downwards, and the
     dead zone must swallow a resting stick. */
  REG(USB_GAMEPAD_STATE) = USB_GAMEPAD_VALID | (1u << 24);
  /* 0x88 = {LY[15:8], LX[15:8], RY}: full-scale X (0x7F), half-scale Y (0x40). */
  REG(USB_GAMEPAD_LEFT_AXIS) = ((uint32_t)0x40u << 24) | ((uint32_t)0x7Fu << 16);
  in = poll_bytes(0, 0); assert(in.ax == 254 && in.ay == -128);  /* top byte is Q7: 127*2 */
  REG(USB_GAMEPAD_LEFT_AXIS) = ((uint32_t)0x13u << 24) | ((uint32_t)0x13u << 16);  /* ~5% both axes */
  in = poll_bytes(0, 0); assert(in.ax == 0 && in.ay == 0);
  REG(USB_GAMEPAD_LEFT_AXIS) = 0;
  in = poll_bytes(0, 0); assert(in.ax == 0 && in.ay == 0);
  /* Unplugging must not leave the hub/settings readout on the last stick
     vector; games get a zeroed out.ax/ay either way, but gc_gamepad_axis_x()
     is the diagnostic path. */
  REG(USB_GAMEPAD_STATE) = USB_GAMEPAD_VALID | (1u << 24);
  REG(USB_GAMEPAD_LEFT_AXIS) = ((uint32_t)0x40u << 24) | ((uint32_t)0x7Fu << 16);
  in = poll_bytes(0, 0); assert(in.ax == 254 && gc_gamepad_axis_x() == 254);
  REG(USB_GAMEPAD_STATE) = 0;
  in = poll_bytes(0, 0); assert(in.ax == 0 && gc_gamepad_axis_x() == 0 && gc_gamepad_axis_y() == 0);
  /* A receiver that is enumerated but not VALID (unplugged, re-enumerating)
     must not queue a stale rumble packet for the next connection. */
  REG(USB_GAMEPAD_RUMBLE_CMD) = 0x11111111u;
  REG(USB_GAMEPAD_RUMBLE) = 0x22222222u;
  gc_rumble(100, 100);
  assert(REG(USB_GAMEPAD_RUMBLE_CMD) == 0x11111111u);
  assert(REG(USB_GAMEPAD_RUMBLE) == 0x22222222u);
  gc_reset_input();
  assert(gc_isqrt(0) == 0 && gc_isqrt(1) == 1 && gc_isqrt(0xffffffffu) == 65535);
  for (uint32_t n = 0; n < 100000; n += 13) {
    uint32_t r = gc_isqrt(n); assert(r * r <= n && (r + 1) * (r + 1) > n);
  }
  unsigned char output[16];
  const unsigned char fixed[] = {0x73, 0x74, 0x72, 0x76, 0x71, 0xc4, 0xc2, 0x01, 0};
  /* Validate real generated assets too, through the C decoder. */
  (void)fixed;
  const unsigned char stored[] = {1, 3, 0, 0xfc, 0xff, 'a', 'b', 'c'};
  assert(gc_inflate(stored, sizeof(stored), output, sizeof(output), 0) == 3);
  assert(!memcmp(output, "abc", 3));
  assert(gc_inflate(stored, sizeof(stored) - 1, output, sizeof(output), 0) < 0);
  const char *assets[] = {"gc_sh_atlas_z.bin", "gc_ecs_atlas_z.bin", "gc_ecs_tiles_z.bin", "gc_ascii8_z.bin"};
  for (unsigned i = 0; i < 4; i++) {
    char path[160]; snprintf(path, sizeof(path), "game_center/assets/build/%s", assets[i]);
    FILE *f = fopen(path, "rb"); assert(f);
    unsigned char compressed[200000], *decoded = malloc(1024 * 1024);
    assert(decoded);
    size_t n = fread(compressed, 1, sizeof(compressed), f); fclose(f);
    assert(n > 4 && gc_inflate(compressed, n, decoded, 1024 * 1024, 0) > 0);
    assert(gc_inflate(compressed, n - 2, decoded, 1024 * 1024, 0) < 0);
    free(decoded);
  }
  puts("Game center input: held/release/split packets/buttons; assets and integer sqrt PASS");
}
