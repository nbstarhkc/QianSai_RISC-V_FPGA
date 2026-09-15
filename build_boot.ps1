param([string]$Define='')
$ErrorActionPreference='Stop'
# Builds the UART bootloader into the on-chip RAM initialisation files.
# The application itself is built by build_app.ps1 and sent over the serial
# port, so it is NOT embedded in the bitstream any more.
# -Define 传一个额外的 -D（应用中心多镜像：-Define "-DRR_BOOT_SLOT=0x390000u"）
$compiler='D:\Efinity\efinity-riscv-ide-2026.1\toolchain\bin\riscv-none-elf-gcc.exe'
Push-Location $PSScriptRoot
try {
 New-Item -ItemType Directory -Force firmware\build | Out-Null
 & $compiler -march=rv32im_zicsr_zifencei -mabi=ilp32 -Os -ffreestanding -fno-builtin -fno-pic -msmall-data-limit=0 -Wall -nostdlib -nostartfiles -I bsp\include -I embedded_sw\soc\software\standalone\driver '-Wl,--no-relax' '-Wl,-T,firmware/link.ld' '-Wl,-Map,firmware/build/boot.map' $Define firmware\start.S firmware\boot.c -o firmware\build\boot.elf
 if($LASTEXITCODE -ne 0) { throw 'Bootloader compilation failed' }
 & 'D:\Efinity\efinity-riscv-ide-2026.1\toolchain\bin\riscv-none-elf-size.exe' firmware\build\boot.elf
 & 'D:\Efinity\efinity-riscv-ide-2026.1\toolchain\bin\riscv-none-elf-objcopy.exe' -O binary firmware\build\boot.elf firmware\build\boot.bin
 if($LASTEXITCODE -ne 0) { throw 'Bootloader binary conversion failed' }
 $payload=[IO.File]::ReadAllBytes((Join-Path $PSScriptRoot 'firmware/build/boot.bin'))
 if($payload.Length -gt 3072) { throw 'Bootloader exceeds the 3 KiB code allocation' }
 $ramImage=New-Object byte[] 4096
 [Array]::Copy($payload,$ramImage,$payload.Length)
 # ！！几何必须与 SoC 的 RTL 一致 ！！本工程重新生成 SoC 后 OCR 是
 #   reg [7:0] ram_symbol0..7 [0..511]  —— 8 lane x 512 字节（64 位数据宽度），
 # 不是幸存者那边的 4 lane x 1024（32 位）。写错几何会让 loader 整段错位、
 # 板上表现是"串口一行都不出"。等价工具：tools/ram_init_new_geom.py。
 $initDirs=@($PSScriptRoot,(Join-Path $PSScriptRoot 'ip/soc'),(Join-Path $PSScriptRoot 'ip/soc/source/hardware/netlist'))
 foreach($lane in 0..7) {
  $lines=for($word=0;$word -lt 512;$word++) { [Convert]::ToString($ramImage[$word*8+$lane],2).PadLeft(8,'0') }
  $text=[string]::Join("`n",[string[]]$lines)+"`n"
  foreach($initDir in $initDirs) {
   $initPath=Join-Path $initDir ('EfxSapphireSoc.v_toplevel_system_ramA_logic_ram_symbol'+$lane+'.bin')
   [IO.File]::WriteAllText($initPath,$text,(New-Object Text.ASCIIEncoding))
  }
 }
 Write-Host ('Boot RAM initialised with bootloader ('+$payload.Length+' bytes). Recompile the FPGA before programming.')
} finally { Pop-Location }
