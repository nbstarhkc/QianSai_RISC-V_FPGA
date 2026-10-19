/* System benchmark entry point (see firmware/bench.c for the measurement
   rules). Reached from the launcher by pressing the menu button three times. */
#ifndef BENCH_H
#define BENCH_H
#include <stdint.h>

/* Runs the scan, then the interactive split-screen A/B until START/Back is
   pressed. Returns nothing; the caller's framebuffer pointer is left pointing
   at a buffer that is not the presented front buffer. */
void gc_run_bench(uint32_t *fbin);

#endif
