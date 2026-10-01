"""One-off token rename while bringing the branch shmup into game_center."""
from pathlib import Path

p = Path("game_center/firmware/game_shmup_branch.c")
s = p.read_text(encoding="utf-8")

# The branch source predates main's firmware, so several file-scope names
# collide with game.h / hw.c. Keep the game logic but move its identifiers into
# the shmup namespace.
for old, new in (
    ("MAX_ENEMY", "SH_MAX_ENEMY"),
    ("MAX_PB", "SH_MAX_PB"),
    ("MAX_EB", "SH_MAX_EB"),
    ("MAX_BOOM", "SH_MAX_BOOM"),
    ("MAX_MET", "SH_MAX_MET"),
    ("NSTARS", "SH_NSTARS"),
    ("reset_game", "sh_reset_game"),
    ("fill_rect", "sh_fill_rect"),
    ("score", "sh_score"),
    ("frame", "sh_frame"),
):
    s = s.replace(old, new)

# `blit` is both the branch's three-argument sprite helper and hw.c's command
# entry point. Rename only the branch helper (its call sites have three
# arguments in this file).
s = s.replace("static void blit(int id, int x, int y)", "static void sh_blit_sprite(int id, int x, int y)")
s = s.replace("blit(id, x, y);", "sh_blit_sprite(id, x, y);")
s = s.replace("blit(S_PLAYER, W - 40", "sh_blit_sprite(S_PLAYER, W - 40")

# The branch's private UART helpers are now main's hw.c services.
s = s.replace(
    'static void putc_(char c) { while (((REG(SYSTEM_UART_0_IO_CTRL + 4) >> 16) & 255) == 0) {} REG(SYSTEM_UART_0_IO_CTRL) = (uint32_t)c; }\n',
    "",
)
s = s.replace('static void puts_(const char* s) { while (*s) putc_(*s++); }\n', "")
s = s.replace(
    'static void hex_(uint32_t v) { for (int n = 28; n >= 0; n -= 4) putc_("0123456789abcdef"[(v >> n) & 15]); }\n',
    "",
)

p.write_text(s, encoding="utf-8")
