# Builds firmware/main.c into blit.bin and writes the SoC boot-RAM init files.
# Requires EFINITY_RISCV_TOOLCHAIN = the toolchain bin dir holding riscv-none-elf-gcc.exe.
$ErrorActionPreference='Stop'
if(-not $env:EFINITY_RISCV_TOOLCHAIN) { throw 'EFINITY_RISCV_TOOLCHAIN is not set; point it at the RISC-V toolchain bin directory that contains riscv-none-elf-gcc.exe' }
$toolchain=$env:EFINITY_RISCV_TOOLCHAIN
$compiler=Join-Path $toolchain 'riscv-none-elf-gcc.exe'
$size=Join-Path $toolchain 'riscv-none-elf-size.exe'
$objcopy=Join-Path $toolchain 'riscv-none-elf-objcopy.exe'
Push-Location $PSScriptRoot
try {
 New-Item -ItemType Directory -Force firmware\build | Out-Null
 & $compiler -march=rv32im_zicsr_zifencei -mabi=ilp32 -Os -ffreestanding -fno-builtin -fno-pic -msmall-data-limit=0 -Wall -Wextra -Werror -nostdlib -nostartfiles -I bsp\include '-Wl,--no-relax' '-Wl,-T,firmware/link.ld' '-Wl,-Map,firmware/build/blit.map' firmware\start.S firmware\main.c -o firmware\build\blit.elf
 if($LASTEXITCODE -ne 0) { throw 'Firmware compilation failed' }
 & $size firmware\build\blit.elf
 & $objcopy -O binary firmware\build\blit.elf firmware\build\blit.bin
 if($LASTEXITCODE -ne 0) { throw 'Firmware binary conversion failed' }
 # Byte lanes match the official BmbOnChipRam $readmemb initialization.
 $payload=[IO.File]::ReadAllBytes((Join-Path $PSScriptRoot 'firmware/build/blit.bin'))
 if($payload.Length -gt 3072) { throw 'Firmware exceeds the 3 KiB code allocation' }
 $ramImage=New-Object byte[] 4096
 [Array]::Copy($payload,$ramImage,$payload.Length)
 $initDirs=@($PSScriptRoot,(Join-Path $PSScriptRoot 'ip/soc'),(Join-Path $PSScriptRoot 'ip/soc/source/hardware/netlist'))
 foreach($lane in 0..3) {
  $lines=for($word=0;$word -lt 1024;$word++) { [Convert]::ToString($ramImage[$word*4+$lane],2).PadLeft(8,'0') }
  foreach($initDir in $initDirs) {
   $initPath=Join-Path $initDir ('EfxSapphireSoc.v_toplevel_system_ramA_logic_ram_symbol'+$lane+'.bin')
   [IO.File]::WriteAllLines($initPath,[string[]]$lines,[Text.Encoding]::ASCII)
  }
 }
 Write-Host ('Boot RAM initialized with '+$payload.Length+' bytes. Recompile the FPGA before programming.')
} finally { Pop-Location }
