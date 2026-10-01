#!/bin/sh
# Temporary helper: build the host world-render regression with RECOVERABLE
# UBSan so every undefined-behaviour site is reported in one run instead of
# aborting at the first (-fno-sanitize-recover=all in test_kit.py).
cd /mnt/c/Users/31212/Desktop/riscv_hdmi/riscv_hdmi || exit 1
gcc -DKIT_HOST -std=c11 -O1 -g -Wall -Wextra \
 -ffunction-sections -fdata-sections \
 -I embedded_sw/soc/bsp/efinix/EfxSapphireSoc/include \
 -fsanitize=address,undefined -fno-pie -no-pie \
 -Wl,--gc-sections,-Ttext-segment=0x10000000,-z,noexecstack \
 tests/test_world_render.c firmware/render.c firmware/tile.c firmware/affine.c \
 firmware/locale/font_zh.c firmware/kit/runtime.c firmware/kit/math.c \
 firmware/kit/visual.c firmware/kit/data.c firmware/kit/effects.c firmware/kit/demo.c \
 firmware/kit/atlas.S firmware/kit/player_frames.S firmware/kit/ground.S \
 firmware/kit/effects_pixels.S -o /tmp/wr_scan || exit 2
/tmp/wr_scan 2>&1 | grep -E "runtime error|PASS" | sed 's/^ *//' | sort -u
