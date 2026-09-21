#include "gc_host.h"
#define malloc qb_malloc
#define free(p) qb_free(p)
#define sprintf qb_sprintf
#define log qb_log
#include "../game_center/firmware/qb/qb_hal.c"
#undef malloc
#undef free
#undef sprintf
#undef log

int main(void) {
  host_map(); g_back = FB0;
  for (unsigned i = 0; i < 256; i++) qb_stage_pal[i] = 0xff000000 | i * 0x010101;
  for (unsigned x = 0; x < QB_MAP_W; x++) for (unsigned y = 0; y < QB_MAP_H; y++)
    qb_stage_idx[x * QB_MAP_H + y] = (x * 17 + y * 7) & 255;
  const unsigned cams[] = {0,2,255,256,319,320,321,575,576,1024,1344,0};
  for (unsigned c = 0; c < sizeof(cams) / sizeof(cams[0]); c++) {
    if (cams[c] < qb_ring_last_cam) qb_ring_filled = 0;
    g_mapX = cams[c]; g_mapY = c % 2 ? 160 : 0;
    ring_require(g_mapX); drawStageRing();
    for (unsigned y = 0; y < QB_GAME_H; y++) for (unsigned x = 0; x < QB_GAME_W; x++) {
      uint32_t actual = REG(g_back + (QB_OFFSET_Y + y) * STRIDE + (QB_OFFSET_X + x) * 4);
      uint32_t expected = qb_stage_pal[qb_stage_idx[(g_mapX + x) * QB_MAP_H + g_mapY + y]];
      assert(actual == expected);
    }
    ring_prefetch(g_mapX, 6); qb_ring_last_cam = g_mapX;
  }
  for (unsigned i = 0; i < QB_TITLE_ARGB_BYTES / 4; i++) REG(QB_ATLAS_TITLE + i * 4) = 0xffabcdef;
  const int positions[][2] = {{60,-44},{-198,0},{318,100},{100,222}};
  for (unsigned p = 0; p < 4; p++) {
    for (unsigned i = 0; i < W * H; i++) REG(FB0 + i * 4) = 0xff123456;
    SPR_init(); SPR_addSpriteSafe(&k_titleSprite, positions[p][0], positions[p][1], 0); drawSprites();
    unsigned drawn = 0;
    for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) {
      uint32_t pixel = REG(FB0 + y * STRIDE + x * 4);
      if (x < QB_OFFSET_X || x >= QB_OFFSET_X + QB_GAME_W || y < QB_OFFSET_Y || y >= QB_OFFSET_Y + QB_GAME_H)
        assert(pixel == 0xff123456);
      else drawn += pixel == 0xffabcdef;
    }
    assert(drawn > 0);
  }
  VDP_drawText("ABC", 4, 3); VDP_drawText("XY", 4, 3);
  assert(g_text[3][4] == 'X' && g_text[3][5] == 'Y' && g_text[3][6] == 'C');
  VDP_clearText(5,3,1); assert(g_text[3][4] == 'X' && !g_text[3][5] && g_text[3][6] == 'C');
  for (int round = 0; round < 100; round++) {
    void *a = qb_malloc(7), *b = qb_malloc(31), *c = qb_malloc(1000);
    assert(a && b && c && !((uintptr_t)a & 7) && !((uintptr_t)b & 7) && !((uintptr_t)c & 7));
    qb_free(b); qb_free(a); qb_free(c);
    assert(g_head->free && !g_head->next && g_head->size == QB_HEAP_SIZE - sizeof(blk_t));
  }
  assert(!qb_malloc((size_t)-1));
  assert(F32_div(FIX32(-12), FIX32(3)) == FIX32(-4));
  assert(F16_div(FIX16(-12), FIX16(3)) == FIX16(-4));
  assert(F16_toFix32(FIX16(-12)) == FIX32(-12));
  assert(F32_int(FIX32(-12.5)) == FIX32(-13));
  SPR_init();
  Sprite *s = SPR_addSpriteSafe(&k_shipSprite, 0, 0, 0);
  assert(SPR_isVisible(s, FALSE));
  SPR_setVisibility(s, SPR_isVisible(s, FALSE) ? HIDDEN : VISIBLE);
  assert(!SPR_isVisible(s, FALSE));
  SPR_setVisibility(s, SPR_isVisible(s, FALSE) ? HIDDEN : VISIBLE);
  assert(SPR_isVisible(s, FALSE));
  puts("QB: map orientation/wrap/restart pixels, sprite viewport clipping, text and heap PASS");
}
