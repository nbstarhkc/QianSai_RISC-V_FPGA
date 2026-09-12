$ErrorActionPreference='Stop'
# Builds the quantum-burst DDR application image.
#   game sources : qb/src (MIT, pmprog/Devon Powell) - only two marked porting edits
#   HAL          : firmware/hal (genesis.h + qb_hal.c)
#   assets       : tools/qb_assets.py converts the repo's own PNGs on the PC
# The stage map is uploaded separately (send_asset.py) because it is 2.5 MB.
$compiler='D:\Efinity\efinity-riscv-ide-2026.1\toolchain\bin\riscv-none-elf-gcc.exe'
$objcopy ='D:\Efinity\efinity-riscv-ide-2026.1\toolchain\bin\riscv-none-elf-objcopy.exe'
$size    ='D:\Efinity\efinity-riscv-ide-2026.1\toolchain\bin\riscv-none-elf-size.exe'
Push-Location $PSScriptRoot
try {
 New-Item -ItemType Directory -Force firmware\build | Out-Null

 & python tools\qb_assets.py
 if($LASTEXITCODE -ne 0) { throw 'Asset conversion failed' }

 Push-Location firmware\build
 try {
  foreach($n in @('qb_ship','qb_mine','qb_title','qb_font')) {
   & $objcopy -I binary -O elf32-littleriscv -B riscv "$n.bin" "$n.o"
   if($LASTEXITCODE -ne 0) { throw "objcopy failed for $n" }
  }
 } finally { Pop-Location }

 $srcs = @('firmware\start_app.S','firmware\hal\qb_hal.c') + `
         (Get-ChildItem -Recurse -Filter *.c qb\src | ForEach-Object { $_.FullName })
 & $compiler -march=rv32im_zicsr_zifencei -mabi=ilp32 -O2 -ffreestanding -fno-builtin -fno-pic `
   -msmall-data-limit=0 -Wall -Wextra -Wno-unused-parameter -nostdlib -nostartfiles `
   -I firmware\hal -I qb\gen -I qb\inc -I qb\src -I bsp\include `
   '-Wl,--no-relax' '-Wl,-T,firmware/link_app.ld' '-Wl,-Map,firmware/build/app.map' `
   $srcs firmware\build\qb_ship.o firmware\build\qb_mine.o firmware\build\qb_title.o firmware\build\qb_font.o -o firmware\build\app.elf
 if($LASTEXITCODE -ne 0) { throw 'Application compilation failed' }
 & $size firmware\build\app.elf
 & $objcopy -O binary firmware\build\app.elf firmware\build\app.bin
 if($LASTEXITCODE -ne 0) { throw 'Application binary conversion failed' }
 $len=(Get-Item 'firmware/build/app.bin').Length
 Write-Host ('quantum-burst image: firmware/build/app.bin ('+$len+' bytes). Map asset: firmware/build/qb_map.bin')
} finally { Pop-Location }
