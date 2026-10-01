/* Launcher entry for the ported quantum-burst (MIT).

   The game's own state machine runs inside the game center's scheduler: the
   launcher calls gc_run_qb(), the ported main() (qbGameMain) plays until Q /
   ESC, and control returns to the launcher without a reset or a re-flash.

   quantum-burst keeps its 1664x384 stage art as a column ring in FB2, so the
   game must double-buffer on FB0/FB1 only: triple buffering is switched off
   for the duration and restored on the way out. */
#include "game.h"
#include "gc_common.h"
#include "genesis.h"

void gc_run_qb(uint32_t *fbin) {
  uint32_t saved_triple = triple_buffer;

  blit_fence();
  present_wait();
  triple_buffer = 0;               /* FB2 belongs to the stage ring here */
  gc_reset_input();
  gc_uart_report("play", "qb");

  qbGameMain(TRUE);

  blit_fence();
  present_wait();
  triple_buffer = saved_triple;
  /* Hand the launcher a buffer that is not on screen: its present() refuses to
     draw into the front buffer. */
  *fbin = (V(0x10) == FB0) ? FB1 : FB0;
  gc_reset_input();
  gc_uart_report("exit", "qb");
}
