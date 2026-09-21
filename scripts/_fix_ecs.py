from pathlib import Path

p = Path("game_center/firmware/game_ecs_branch.c")
s = p.read_text(encoding="utf-8")

s = s.replace('#define ECS_GC_DDR __attribute__((section(".gcram")))',
              '#define ECS_GC_DDR __attribute__((section(".gcram")))\n'
              '#define GPIO_IN REG(SYSTEM_GPIO_0_IO_CTRL)')
s = s.replace("static uint32_t ecs_ticks(void) { return tick(); }\n", "")
s = s.replace("static int err_n;", "static int err_n __attribute__((unused));")
s = s.replace("static void screenshot(void)", "static void __attribute__((unused)) screenshot(void)")
s = s.replace("static void draw_hud(void)", "static void ecs_draw_hud(void)")
s = s.replace("draw_hud();", "ecs_draw_hud();")
s = s.replace("hex_(", "hex(")

# game.h already owns the Kit game's cam_x/cam_y globals.
s = s.replace("cam_x", "ecs_cam_x").replace("cam_y", "ecs_cam_y")

p.write_text(s, encoding="utf-8")
