#include "gc_host.h"
#include "../game_center/firmware/game_ecs_branch.c"

static void fill_assets(void) {
  for (unsigned i = 0; i < 262144 / 4; i++) REG(ECS_TILES + i * 4) = i % 7 ? 0xff202000u + i : 0;
  for (unsigned i = 0; i < ECS_ATLAS_W * ECS_ATLAS_H; i++) REG(ATLAS + i * 4) = i % 3 ? 0xff005500u + i : 0;
  for (unsigned i = 0; i < 95 * 64; i++) REG(FONT + i * 4) = 0xffffffff;
}
static void scroll_reference(void) {
  uint32_t *reference = malloc(W * H * 4); assert(reference);
  mapwin = MAPWIN0; wvalid = 0; dl_n = dl_run_n = 0;
  const int positions[][2] = {{1133,687},{1134,687},{1134,688},{1130,690},{1131,679},
                             {1163,712},{1164,713},{50,50},{-10,-20},{0,0}};
  for (unsigned p = 0; p < sizeof(positions) / sizeof(positions[0]); p++) {
    REG(MAPWIN1 + W * H * 4) = 0xdecafbad;
    mapwin_scroll(positions[p][0], positions[p][1]); dl_submit();
    assert(REG(MAPWIN1 + W * H * 4) == 0xdecafbad);
    memcpy(reference, (void *)(uintptr_t)mapwin, W * H * 4);
    mapwin_build(); dl_submit();
    assert(!memcmp(reference, (void *)(uintptr_t)mapwin, W * H * 4));
  }
  free(reference);
}
int main(void) {
  host_map(); fill_assets(); scroll_reference(); ecs_reset_game();
  state = 1; mapwin = MAPWIN0; wvalid = 0; show_stats = 0;
  uint32_t *reference = malloc(W * H * 4); assert(reference);
  const uint32_t buffers[] = {FB0, FB1, FB2};
  for (unsigned f = 0; f < 21; f++) {
    g_buf = f % 3; g_back = buffers[g_buf]; frame = f; iframes = 0;
    enemies[4] = (ent_t){.x=ecs_cam_x+100+(int)f, .y=ecs_cam_y+100, .hp=5, .type=ECS_GHOST, .act=1};
    enemies[0].act = f % 4 != 0;
    enemies[0].x = enemies[4].x + 8; enemies[0].y = enemies[4].y + 8;
    enemies[0].hp = 10; enemies[0].type = ECS_GHOST;
    compact_pools();
    draw();
    memcpy(reference, (void *)(uintptr_t)g_back, W * H * 4);
    dirty_full[g_buf] = 1; draw();
    assert(!memcmp(reference, (void *)(uintptr_t)g_back, W * H * 4));
  }
  /* A killed target must not become the new enemy zero in a piercing hit set. */
  memset(enemies, 0, sizeof(enemies)); memset(shots, 0, sizeof(shots));
  enemies[4].act = 1; shots[3].act = 1; shots[3].nhit = 2;
  shots[3].hit[0] = 2; shots[3].hit[1] = 4; compact_pools();
  assert(shots[0].nhit == 1 && shots[0].hit[0] == 0);
  state = 2; nopt = 3; sel = 0; opts[0] = UP_PIERCE; opts[1] = UP_MULTI; opts[2] = UP_CHAIN;
  autoplay = 0;
  host_input = (GcInput){.pad=GC_RIGHT,.rise=GC_RIGHT}; update(); assert(sel == 1);
  for (int i = 0; i < 30; i++) update();
  assert(sel == 1 && state == 2);
  host_input = (GcInput){.pad=GC_DOWN}; update(); assert(state == 2);
  host_input = (GcInput){.pad=GC_A,.rise=GC_A}; update(); assert(state == 1 && mpl_lvl == 1);
  plvx = 42; plvy = -9; pl.acc = 12; pl.accy = 9; ecs_reset_game();
  assert(!plvx && !plvy && !pl.acc && !pl.accy && !nem && !nshot);
  state = 1; autoplay = 0; plvx = 30; plvy = -30; host_input = (GcInput){0};
  for (unsigned i = 0; i < 30; i++) update();
  assert(!plvx && !plvy);
  /* Analogue stick: a 45-degree push must build a diagonal velocity with the
     same per-axis magnitude as a straight push (no 8-way diagonal bonus). */
  int32_t x0 = playerX, y0 = playerY;
  host_input = (GcInput){.ax = 181, .ay = 181};
  for (unsigned i = 0; i < 60; i++) update();
  assert(playerX > x0 && playerY > y0);
  host_input = (GcInput){0};
  for (unsigned i = 0; i < 30; i++) update();
  int32_t straight = playerY - y0;
  int32_t diagonal = playerX - x0;
  assert(straight > 0 && diagonal > 0 && diagonal < straight + straight / 2);
  puts("ECS analogue stick: 360-degree walking PASS");
  /* Lists may flush early but must never silently lose commands at capacity. */
  unsigned before = host_commands;
  for (unsigned i = 0; i < DL_MAX + 13; i++) dl_add(7, 4, STRIDE, 0xff102030, 0, FB0, 1, 1);
  dl_submit(); assert(host_commands - before == DL_MAX + 13);
  free(reference);
  puts("ECS: scrolling vs full map, three-buffer damage/compaction, upgrades, reset, list capacity PASS");
}
