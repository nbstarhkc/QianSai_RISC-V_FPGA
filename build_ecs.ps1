$ErrorActionPreference='Stop'
# Builds the ecs-survivors faithful port as the DDR application image.
#   art   : Kenney "Space Shooter Extension" (CC0) + generated floor, sliced by
#           tools/make_ecs_assets.py  (firmware/build/ecs_atlas.bin, ecs_bg.bin)
#   entry : firmware/ecs.c (self-contained; only submits hardware commands)
$compiler='D:\Efinity\efinity-riscv-ide-2026.1\toolchain\bin\riscv-none-elf-gcc.exe'
$objcopy ='D:\Efinity\efinity-riscv-ide-2026.1\toolchain\bin\riscv-none-elf-objcopy.exe'
$size    ='D:\Efinity\efinity-riscv-ide-2026.1\toolchain\bin\riscv-none-elf-size.exe'
Push-Location $PSScriptRoot
try {
 New-Item -ItemType Directory -Force firmware\build | Out-Null
 & python tools\make_ecs_assets.py
 if($LASTEXITCODE -ne 0) { throw 'Art build failed' }
 Push-Location firmware\build
 try {
  foreach($n in @('ecs_atlas','qb_font')) {
   & $objcopy -I binary -O elf32-littleriscv -B riscv "$n.bin" "$n.o"
   if($LASTEXITCODE -ne 0) { throw "objcopy failed for $n" }
  }
 } finally { Pop-Location }
 & $compiler -march=rv32im_zicsr_zifencei -mabi=ilp32 -O2 -ffreestanding -fno-builtin -fno-pic `
   -msmall-data-limit=0 -Wall -Wextra -Wno-unused-parameter -nostdlib -nostartfiles `
   -I bsp\include -I firmware\hal `
   '-Wl,--no-relax' '-Wl,-T,firmware/link_app.ld' '-Wl,-Map,firmware/build/ecs.map' `
   firmware\start_app.S firmware\ecs.c firmware\build\ecs_atlas.o firmware\build\qb_font.o `
   -o firmware\build\ecs.elf
 if($LASTEXITCODE -ne 0) { throw 'Compilation failed' }
 & $size firmware\build\ecs.elf
 & $objcopy -O binary firmware\build\ecs.elf firmware\build\ecs.bin
 if($LASTEXITCODE -ne 0) { throw 'Binary conversion failed' }
 Write-Host ('vsurv image: firmware/build/ecs.bin (' + (Get-Item 'firmware/build/ecs.bin').Length + ' bytes), floor: firmware/build/ecs_bg.bin')
} finally { Pop-Location }
