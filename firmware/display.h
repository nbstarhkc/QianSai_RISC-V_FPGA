#ifndef DISPLAY_CONFIG_H
#define DISPLAY_CONFIG_H
/* Effective framebuffer geometry.  This is the single software-side switch:
   changing the mode also requires the matching RTL video_scanout parameters,
   PLL/SDC clocks and framebuffer bases.  The 640x480 mode uses a native
   640x480@60 HDMI raster; the 640x360 mode remains available for the old
   1280x720 double-scale path.

   Keep W a multiple of 4 so the scanout's 160-beat rows stay 512-byte aligned,
   and keep DISPLAY_H <= 480 for the current 10-bit scanout row counter. */
#define DISPLAY_W        640
#define DISPLAY_H        480
#define DISPLAY_BPP      32
#define DISPLAY_STRIDE   (DISPLAY_W * (DISPLAY_BPP / 8))
#define DISPLAY_FB_BYTES (DISPLAY_H * DISPLAY_STRIDE)

/* 640x480 double buffering: FB0 ends at 0x22C000, FB1 at 0x52C000.  FB2 is
   reserved but not presented in this mode (triple buffering needs another
   1.2 MiB and would overlap the Kit/font assets). */
#define DISPLAY_FB0      0x00100000u
#define DISPLAY_FB1      0x00400000u
#define DISPLAY_FB2      0x00540000u
#define DISPLAY_BUFFERS  2

/* Native output raster.  RTL video_scanout is instantiated with the same
   numbers; NEG_SYNC=1 matches the standard 640x480 VGA polarity. */
#define DISPLAY_OUT_W    640
#define DISPLAY_OUT_H    480
#define DISPLAY_OUT_HZ   60
#define DISPLAY_NEG_SYNC 1
#endif
