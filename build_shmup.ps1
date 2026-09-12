$ErrorActionPreference='Stop'
# Builds our own Thunder-Fighter style shmup as the DDR application image.
#   art   : Kenney "Space Shooter Extension" (CC0) sliced by tools/make_shmup_assets.py
#   entry : firmware/shmup.c (self-contained; only submits hardware commands)
$compiler='D:\Efinity\efinity-riscv-ide-2026.1\toolchain\bin\riscv-none-elf-gcc.exe'
$objcopy ='D:\Efinity\efinity-riscv-ide-2026.1\toolchain\bin\riscv-none-elf-objcopy.exe'
$size    ='D:\Efinity\efinity-riscv-ide-2026.1\toolchain\bin\riscv-none-elf-size.exe'
Push-Location $PSScriptRoot
try {
 New-Item -ItemType Directory -Force firmware\build | Out-Null
 & python tools\make_shmup_assets.py
 if($LASTEXITCODE -ne 0) { throw 'Art build failed' }
 Push-Location firmware\build
 try {
  foreach($n in @('sh_atlas','qb_font')) {
   & $objcopy -I binary -O elf32-littleriscv -B riscv "$n.bin" "$n.o"
   if($LASTEXITCODE -ne 0) { throw "objcopy failed for $n" }
  }
 } finally { Pop-Location }
 & $compiler -march=rv32im_zicsr_zifencei -mabi=ilp32 -O2 -ffreestanding -fno-builtin -fno-pic `
   -msmall-data-limit=0 -Wall -Wextra -Wno-unused-parameter -nostdlib -nostartfiles `
   -I bsp\include -I firmware\hal `
   '-Wl,--no-relax' '-Wl,-T,firmware/link_app.ld' '-Wl,-Map,firmware/build/shmup.map' `
   firmware\start_app.S firmware\shmup.c firmware\build\sh_atlas.o firmware\build\qb_font.o `
   -o firmware\build\shmup.elf
 if($LASTEXITCODE -ne 0) { throw 'Compilation failed' }
 & $size firmware\build\shmup.elf
 & $objcopy -O binary firmware\build\shmup.elf firmware\build\shmup.bin
 if($LASTEXITCODE -ne 0) { throw 'Binary conversion failed' }
 Write-Host ('shmup image: firmware/build/shmup.bin (' + (Get-Item 'firmware/build/shmup.bin').Length + ' bytes), background: firmware/build/sh_bg.bin')
} finally { Pop-Location }
