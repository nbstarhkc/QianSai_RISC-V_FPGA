#include "gc_host.h"
#include "../game_center/firmware/game_shmup_branch.c"

int main(void) {
  host_map();
  for (unsigned y = 0; y < SH_ATLAS_H; y++) for (unsigned x = 0; x < SH_ATLAS_W; x++)
    REG(ATLAS + (y * SH_ATLAS_W + x) * 4) = x % 4 ? 0xff005500u + y : 0;
  for (unsigned i = 0; i < 95 * 64; i++) REG(FONT + i * 4) = 0xffffffff;
  sh_make_backdrop(); init_stars(); sh_reset_game();
  uint32_t *reference = malloc(H * STRIDE); assert(reference);
  for (int f = 0; f < 24; f++) {
    g_buf = f % 2; g_back = g_buf ? FB1 : FB0;
    sh_frame = f; invuln = 0;
    playerX = 300 + f;
    enemies[0].act = f % 5 != 0; enemies[0].type = S_ENEMY1;
    enemies[0].x = 300; enemies[0].y = 200 + f;
    enemies[1].act = 1; enemies[1].type = S_ENEMY2;
    enemies[1].x = 304 + f; enemies[1].y = 204;
    enemies[2].act = 1; enemies[2].type = S_ENEMY3;
    enemies[2].x = 5; enemies[2].y = -10 + f;
    draw();
    memcpy(reference, (void *)(uintptr_t)g_back, H * STRIDE);
    for (int i = 0; i < SH_NSTARS; i++) star_y[i] = (star_y[i] + H - 3) % H;
    sh_full[g_buf] = 1;
    draw();
    assert(!memcmp(reference, (void *)(uintptr_t)g_back, H * STRIDE));
  }
  host_front = FB0;
  unsigned before = host_commands;
  sh_reset_game(); assert(host_commands == before);
  g_buf = 1; g_back = FB1; draw();
  assert(sh_full[0] && !sh_full[1]);
  host_front = 0;
  sh_in_fire = 1;
  for (int i = 0; i < 60; i++) update();
  int bullets = 0;
  for (int i = 0; i < SH_MAX_PB; i++) bullets += pbul[i].act;
  assert(bullets > 1);
  gameover = 1; sh_in_restart = 0; update(); assert(gameover);
  sh_in_restart = 1; update(); assert(!gameover && lives == 3);
  free(reference);
  puts("Shmup: overlap/edge clipping/dirty vs full pixels, continuous fire, safe restart PASS");
}
