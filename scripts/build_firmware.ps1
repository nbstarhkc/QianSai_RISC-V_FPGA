# Builds firmware/main.c into blit.bin and writes the SoC boot-RAM init files.
# Requires EFINITY_RISCV_TOOLCHAIN = the toolchain bin dir holding riscv-none-elf-gcc.exe.
$ErrorActionPreference='Stop'
if(-not $env:EFINITY_RISCV_TOOLCHAIN) { throw 'EFINITY_RISCV_TOOLCHAIN is not set; point it at the RISC-V toolchain bin directory that contains riscv-none-elf-gcc.exe' }
$toolchain=$env:EFINITY_RISCV_TOOLCHAIN
$compiler=Join-Path $toolchain 'riscv-none-elf-gcc.exe'
$size=Join-Path $toolchain 'riscv-none-elf-size.exe'
$objcopy=Join-Path $toolchain 'riscv-none-elf-objcopy.exe'
$root=Split-Path $PSScriptRoot -Parent
Push-Location $root
try {
 New-Item -ItemType Directory -Force firmware\build | Out-Null
 & $compiler -march=rv32im_zicsr_zifencei -mabi=ilp32 -Os -ffreestanding -fno-builtin -fno-pic -msmall-data-limit=0 -Wall -Wextra -Werror -nostdlib -nostartfiles -I bsp\include '-Wl,--no-relax' '-Wl,-T,firmware/link.ld' '-Wl,-Map,firmware/build/blit.map' firmware\start.S firmware\main.c -o firmware\build\blit.elf
 if($LASTEXITCODE -ne 0) { throw 'Firmware compilation failed' }
 & $size firmware\build\blit.elf
 & $objcopy -O binary firmware\build\blit.elf firmware\build\blit.bin
 if($LASTEXITCODE -ne 0) { throw 'Firmware binary conversion failed' }
 # RAM geometry is derived from the template that IP generation leaves in ip/soc:
 # 4 byte lanes, one 8-bit line per byte, depth = OCR bytes / lane. Generate rewrites
 # these templates with a default stub, so ALWAYS run this script after regenerating
 # the IP and BEFORE compiling the FPGA, otherwise the bitstream boots without firmware.
 $template=Join-Path $root 'ip/soc/EfxSapphireSoc.v_toplevel_system_ramA_logic_ram_symbol0.bin'
 if(-not (Test-Path $template)) { throw 'Missing ip/soc RAM init template; generate the SoC IP first' }
 $ramWords=[IO.File]::ReadAllLines($template).Count
 $ramBytes=4*$ramWords
 $payload=[IO.File]::ReadAllBytes((Join-Path $root 'firmware/build/blit.bin'))
 if($payload.Length -gt $ramBytes-0x1000) { throw ('Firmware ('+$payload.Length+' B) leaves no 4 KiB headroom in the '+($ramBytes/1KB)+' KiB boot RAM') }
 $ramImage=New-Object byte[] $ramBytes
 [Array]::Copy($payload,$ramImage,$payload.Length)
 $initDirs=@($root,(Join-Path $root 'ip/soc'),(Join-Path $root 'ip/soc/source/hardware/netlist'))
 foreach($lane in 0..3) {
  $lines=for($word=0;$word -lt $ramWords;$word++) { [Convert]::ToString($ramImage[$word*4+$lane],2).PadLeft(8,'0') }
  foreach($initDir in $initDirs) {
   $initPath=Join-Path $initDir ('EfxSapphireSoc.v_toplevel_system_ramA_logic_ram_symbol'+$lane+'.bin')
   [IO.File]::WriteAllLines($initPath,[string[]]$lines,[Text.Encoding]::ASCII)
  }
 }
 # All three copies must carry the firmware: synthesis resolves $readmemb against
 # one of them, and a stale/empty copy silently produces a firmware-less bitstream.
 $expect=[Convert]::ToString($ramImage[0],2).PadLeft(8,'0')
 foreach($initDir in $initDirs) {
  $initPath=Join-Path $initDir ('EfxSapphireSoc.v_toplevel_system_ramA_logic_ram_symbol0.bin')
  $lines=[IO.File]::ReadAllLines($initPath)
  if($lines.Count -ne $ramWords -or $lines[0] -ne $expect) { throw "RAM init verification failed for $initPath" }
 }
 Write-Host ('Boot RAM ('+($ramBytes/1KB)+' KiB) initialized with '+$payload.Length+' bytes of firmware in '+$initDirs.Count+' locations. Recompile the FPGA before programming.')
} finally { Pop-Location }
