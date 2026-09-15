#!/usr/bin/env bash
# 编译"应用中心"菜单 app（GAME CENTER）：链接到 DDR 0xC0000，由片上 loader
# 从 Flash 槽 0x380000 装进来（QBAP 头的 word[2] = 0xC0000）。
#   usage: firmware/build_menu.sh
set -e
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
TC="D:/Efinity/efinity-riscv-ide-2026.1/toolchain/bin"
cd "$ROOT"
mkdir -p firmware/build

# 与游戏 app 同样的 ABI（硬件 FPU、单精度 ABI），便于共用 blit2 驱动
CFLAGS="-march=rv32imf_zicsr_zifencei -mabi=ilp32f -ffp-contract=off -Os -ffreestanding -fno-builtin -fno-pic -msmall-data-limit=0 -Wall -nostdlib -nostartfiles"
INC="-Ifirmware -Iboard/bsp/include -Iboard/embedded_sw/soc/software/standalone/driver -Iboard/tools"

"$TC/riscv-none-elf-gcc.exe" $CFLAGS $INC \
  '-Wl,--no-relax' '-Wl,-T,firmware/link_menu.ld' '-Wl,-Map,firmware/build/menu.map' \
  firmware/start_app.S firmware/menu_main.c firmware/menu_font.c \
  firmware/blit2.c firmware/blit2_hal_rv.c \
  -o firmware/build/menu.elf

"$TC/riscv-none-elf-size.exe" firmware/build/menu.elf
"$TC/riscv-none-elf-objcopy.exe" -O binary firmware/build/menu.elf firmware/build/menu.bin
echo "menu image: firmware/build/menu.bin ($(stat -c%s firmware/build/menu.bin) bytes)"
