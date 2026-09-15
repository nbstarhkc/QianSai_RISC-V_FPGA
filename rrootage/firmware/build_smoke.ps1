param(
  [string]$Main = 'smoke_main.c',
  [string]$Out  = 'smoke',
  [string]$Extra = ''
)
$ErrorActionPreference='Stop'
# Builds a board application around the blit2 driver.
#   firmware/start_app.S + firmware/blit2.c + firmware/blit2_hal_rv.c + <main .c>
# The board build always defines SMOKE_BOARD (UART self-check + soc.h).
#
#   .\firmware\build_smoke.ps1                                 -> smoke.bin  (smoke_main.c)
#   .\firmware\build_smoke.ps1 -Main queue_probe.c -Out probe -> probe.bin  (queue_probe.c)
#
# The image is sent over UART by tools/send_app_nops.py / tools/deploy_app.py
# ('APP1' frame), or written into the SPI flash slot by board/tools/make_flash_app.py.
$bin='D:\Efinity\efinity-riscv-ide-2026.1\toolchain\bin'
$gcc="$bin\riscv-none-elf-gcc.exe"
$objcopy="$bin\riscv-none-elf-objcopy.exe"
$size="$bin\riscv-none-elf-size.exe"
Push-Location "$PSScriptRoot\.."
try {
 New-Item -ItemType Directory -Force firmware\build | Out-Null
 $srcs=@('firmware/start_app.S','firmware/blit2.c','firmware/blit2_hal_rv.c',"firmware/$Main")
 & $gcc -march=rv32im_zicsr_zifencei -mabi=ilp32 -Os -ffreestanding -fno-builtin -fno-pic `
   -msmall-data-limit=0 -Wall -Wextra -Wno-unused-parameter -nostdlib -nostartfiles `
   -DSMOKE_BOARD -I firmware -I board/bsp/include $Extra `
   '-Wl,--no-relax' '-Wl,-T,firmware/link_app.ld' "-Wl,-Map,firmware/build/$Out.map" `
   $srcs -o "firmware/build/$Out.elf"
 if($LASTEXITCODE -ne 0) { throw 'compilation failed' }
 & $size "firmware/build/$Out.elf"
 & $objcopy -O binary "firmware/build/$Out.elf" "firmware/build/$Out.bin"
 if($LASTEXITCODE -ne 0) { throw 'objcopy failed' }
 Write-Host ("$Out image: firmware/build/$Out.bin ("+(Get-Item "firmware/build/$Out.bin").Length+' bytes)')
} finally { Pop-Location }
