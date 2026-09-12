$ErrorActionPreference='Stop'
# Builds the UART bootloader into the on-chip RAM initialisation files.
# The application itself is built by build_app.ps1 and sent over the serial
# port, so it is NOT embedded in the bitstream any more.
$compiler='D:\Efinity\efinity-riscv-ide-2026.1\toolchain\bin\riscv-none-elf-gcc.exe'
Push-Location $PSScriptRoot
try {
 New-Item -ItemType Directory -Force firmware\build | Out-Null
 & $compiler -march=rv32im_zicsr_zifencei -mabi=ilp32 -Os -ffreestanding -fno-builtin -fno-pic -msmall-data-limit=0 -Wall -nostdlib -nostartfiles -I bsp\include -I embedded_sw\soc\software\standalone\driver '-Wl,--no-relax' '-Wl,-T,firmware/link.ld' '-Wl,-Map,firmware/build/boot.map' firmware\start.S firmware\boot.c -o firmware\build\boot.elf
 if($LASTEXITCODE -ne 0) { throw 'Bootloader compilation failed' }
 & 'D:\Efinity\efinity-riscv-ide-2026.1\toolchain\bin\riscv-none-elf-size.exe' firmware\build\boot.elf
 & 'D:\Efinity\efinity-riscv-ide-2026.1\toolchain\bin\riscv-none-elf-objcopy.exe' -O binary firmware\build\boot.elf firmware\build\boot.bin
 if($LASTEXITCODE -ne 0) { throw 'Bootloader binary conversion failed' }
 $payload=[IO.File]::ReadAllBytes((Join-Path $PSScriptRoot 'firmware/build/boot.bin'))
 if($payload.Length -gt 3072) { throw 'Bootloader exceeds the 3 KiB code allocation' }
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
 Write-Host ('Boot RAM initialised with bootloader ('+$payload.Length+' bytes). Recompile the FPGA before programming.')
} finally { Pop-Location }
