$ErrorActionPreference='Stop'
# Builds the TigermothGBA DDR application image (the earlier port).
# Kept alongside build_app.ps1 (which now builds quantum-burst).
$compiler='D:\Efinity\efinity-riscv-ide-2026.1\toolchain\bin\riscv-none-elf-gcc.exe'
$objcopy ='D:\Efinity\efinity-riscv-ide-2026.1\toolchain\bin\riscv-none-elf-objcopy.exe'
$size    ='D:\Efinity\efinity-riscv-ide-2026.1\toolchain\bin\riscv-none-elf-size.exe'
Push-Location $PSScriptRoot
try {
 New-Item -ItemType Directory -Force firmware\build | Out-Null
 & python tools\make_atlas.py --sheet game\assets\tigermoth.bin --out firmware\build\atlas.bin --preview tigermoth_assets\atlas
 if($LASTEXITCODE -ne 0) { throw 'Atlas generation failed' }
 Push-Location firmware\build
 try {
  & $objcopy -I binary -O elf32-littleriscv -B riscv atlas.bin atlas.o
  if($LASTEXITCODE -ne 0) { throw 'Atlas objcopy failed' }
 } finally { Pop-Location }
 & $compiler -march=rv32im_zicsr_zifencei -mabi=ilp32 -O2 -ffreestanding -fno-builtin -fno-pic -msmall-data-limit=0 -Wall -Wextra -nostdlib -nostartfiles -I bsp\include -I firmware\hal '-Wl,--no-relax' '-Wl,-T,firmware/link_app.ld' '-Wl,-Map,firmware/build/tigermoth.map' firmware\start_app.S firmware\main_tigermoth.c game\maths.c game\bullets.c game\stage_play_patterns.c game\stage_play_leveldata.c firmware\build\atlas.o -o firmware\build\tigermoth.elf
 if($LASTEXITCODE -ne 0) { throw 'Application compilation failed' }
 & $size firmware\build\tigermoth.elf
 & $objcopy -O binary firmware\build\tigermoth.elf firmware\build\tigermoth.bin
 if($LASTEXITCODE -ne 0) { throw 'Application binary conversion failed' }
 Write-Host 'Tigermoth image: firmware/build/tigermoth.bin (send with send_app.py)'
} finally { Pop-Location }
