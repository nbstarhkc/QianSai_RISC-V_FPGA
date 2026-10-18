OUTPUT_ARCH(riscv)
ENTRY(_start)
/* Application image lives in DDR. Only explicitly selected hot code and mutable
   working state occupy OCR. Flash stores the same contiguous load image. */
MEMORY {
 ddr (rwx) : ORIGIN = 0x00800000, LENGTH = 5M
 hot (rwx) : ORIGIN = 0xF9002000, LENGTH = 12K
 /* CPU-only working memory. The affine engine can only read DDR inside
    0x00800000..0x00d00000 (the five megabytes the application image occupies),
    so scratch that the engine never samples lives far above it instead of
    crowding that window out. Verified on the board by scripts/ddr_hi_probe.py. */
 gchram (rw) : ORIGIN = 0x02000000, LENGTH = 24M
 fonts (rw) : ORIGIN = 0x005A0000, LENGTH = 384K
}
SECTIONS {
 .init : { KEEP(*(.init)) } >ddr
 .cold : { *(.text.ddr .text.ddr.*) } >ddr
 /* Place hot functions BEFORE the generic .text wildcard. Their load addresses
    follow .init in DDR; start.S copies them to their OCR execution addresses. */
 .hot : {
  . = ALIGN(4); __hot_start = .;
  *hw.o(.text .text.*)
  *render.o(.text.transformed .text.visual_identity .text.sprite*
            .text.entity_y .text.player_sprite .text.world_sprite*)
  /* Shared command submission and sprite helpers stay in the 32 KiB OCR.
     Game simulation/world traversal execute from DDR through the I-cache. */
  *(.text.hot .text.hot.*)
  . = ALIGN(4); __hot_end = .;
 } >hot AT>ddr
 __hot_load = LOADADDR(.hot);
 .text : { *(.text .text.*) *(.rodata .rodata.*) . = ALIGN(4); } >ddr
 /* rRootage owns resettable initialized state; restore it on every launch. */
 .rrdata : {
  . = ALIGN(8); __rrdata_start = .;
  KEEP(*rr_*.o(.data .data.* .sdata .sdata.*))
  . = ALIGN(8); __rrdata_end = .;
 } >gchram AT>ddr
 __rrdata_load = LOADADDR(.rrdata);
 .rrbss (NOLOAD) : {
  . = ALIGN(8); __rrbss_start = .;
  KEEP(*rr_*.o(.bss .bss.* .sbss .sbss.* COMMON))
  . = ALIGN(8); __rrbss_end = .;
 } >gchram
 .data : {
  . = ALIGN(4); __data_start = .; *(.data .data.* .sdata .sdata.*)
  . = ALIGN(4); __data_end = .;
 } >hot AT>ddr
 __data_load = LOADADDR(.data);
 /* Zero-initialised statics of the ported game-center games are CPU-only pool
    state, so they belong in the high DDR scratch region with the rest of
    .gcram. This section must be declared BEFORE .bss: the first output section
    whose wildcard matches an input section claims it, and the generic .bss
    wildcard below would otherwise pull ~320 B of game state into OCR and
    overflow the 12 KiB hot region. */
 .gcram_bss (NOLOAD) : {
  . = ALIGN(64); __gcram_bss_start = .;
  *game_ecs_branch.o(.bss .bss.* .sbss .sbss.* COMMON)
  *game_shmup_branch.o(.bss .bss.* .sbss .sbss.* COMMON)
  /* quantum-burst: the branch's own sources (qb_*.o) keep their entity pools,
     the 96 KiB actor heap and the stage index plane here, far above the affine
     window and out of the 12 KiB OCR region. */
  *qb_*.o(.bss .bss.* .sbss .sbss.* COMMON)
 *gc_common.o(.bss .bss.* .sbss .sbss.* COMMON)
 *hub.o(.bss .bss.* .sbss .sbss.* COMMON)
 *runtime.o(.bss.kenemies)
  /* Kit 的 CPU 专用状态（轨迹/死亡/朝向/排序键/运行时计数）：只被 CPU 读写，
     affine 引擎从不把它们当源数据，放在高 DDR 可以把 5 MiB 应用窗口腾出约
     100 KiB（窗口此前只剩约 2 KiB，任何代码增长都会溢出）。 */
  *visual.o(.ddr_bss .ddr_bss.*)
  *runtime.o(.ddr_bss .ddr_bss.*)
  *render.o(.ddr_bss .ddr_bss.*)
  . = ALIGN(4); __gcram_bss_end = .;
 } >gchram
 .bss (NOLOAD) : {
  . = ALIGN(4); __bss_start = .; *(.bss .bss.* .sbss .sbss.*) *(COMMON)
  . = ALIGN(4); __bss_end = .;
 } >hot
 .ddr_bss (NOLOAD) : {
  . = ALIGN(16); __ddr_bss_start = .; *(.ddr_bss .ddr_bss.*)
  . = ALIGN(16); __ddr_bss_end = .;
 } >ddr
 .gcram (NOLOAD) : {
  . = ALIGN(64); __gcram_start = .;
  /* The ECS port owns large entity pools and display-list state. Its
     zero-initialised statics are captured by .gcram_bss above; the game
     reinitialises every live field in ecs_reset_game(). Initialised statics
     (.data) stay in the normal image because they carry values. */
  *(.gcram .gcram.*)
  . = ALIGN(16); __gcram_end = .;
 } >gchram
 __stack_bottom = 0xf9005000;
 __stack_top = 0xf9007dc0;
 /* Persistent font textures: separate from game atlases and ECS maps. Filled
    explicitly by text_gpu_init; no application-image bytes needed. */
 .font_bss (NOLOAD) : { *(.font_bss .font_bss.*) } >fonts
 ASSERT(__bss_end <= __stack_bottom, "hot code/data exceed 12 KiB; move cold code/data to DDR")
 ASSERT(__ddr_bss_end <= 0x00d00000, "DDR state read by the affine engine must stay inside its 5 MiB window; move CPU-only scratch to .gcram")
 /DISCARD/ : { *(.comment .eh_frame .riscv.attributes) }
}
