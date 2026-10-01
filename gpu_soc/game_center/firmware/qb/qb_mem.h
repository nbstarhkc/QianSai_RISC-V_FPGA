/* quantum-burst (MIT) inside the boot game center: where every piece of art
   lives in the engine's DMA window.

   main's blit engine only accepts COPY/BLEND source and destination addresses
   inside 0x00100000..0x00800000 (rtl/blit_dma.v), so the branch's own layout
   (map at 0x00400000 with a widened 16 MiB aperture) cannot be reused as is.
   The game-center layout uses the space main already reserves:

     0x001E1000 .. 0x001FA300   title + mine + 8x8 font atlases  (124 KiB gap
                                between FB0 and FB1)
     0x00400000 .. 0x004D8000   row-major stage ring (FB2 is NOT displayed while
                                quantum-burst runs: the game double-buffers on
                                FB0/FB1 only, so the third framebuffer is free)
     0x004E1000 .. 0x004F5000   ship atlas                    (124 KiB gap above
                                FB2, shared with no other game)

   The 1664x384 stage art is 2.5 MiB of ARGB, which does not fit in the window
   next to three framebuffers. It is therefore shipped as zlib Z_FIXED deflate
   of its 8-bit, column-major index plane (14 KiB in the image) plus a 256-entry
   ARGB palette; the launcher expands it into CPU-only DDR (.gcram) once, and
   the game keeps 576 columns in a row-major ring for DMA scanline copies.
   Camera x only ever moves forward, so 576 columns (320 visible + 256 slack)
   are always enough. */
#ifndef QB_MEM_H
#define QB_MEM_H

#define QB_MAP_W 1664u
#define QB_MAP_H 384u

#define QB_RING_BASE  0x00400000u
#define QB_RING_COLS  576u
#define QB_RING_BYTES (QB_RING_COLS * QB_MAP_H * 4u)

#define QB_ATLAS_TITLE 0x001E1000u
#define QB_ATLAS_MINE  0x001F3C00u
#define QB_FONT_ADDR   0x001F4400u
#define QB_ATLAS_SHIP  0x004E1000u

#endif
