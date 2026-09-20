param([switch]$Hardware)
$ErrorActionPreference='Stop'
Push-Location $PSScriptRoot
try {
 $tc='D:\Efinity\efinity-riscv-ide-2026.1\toolchain\bin'
 New-Item -ItemType Directory -Force firmware/build | Out-Null
 if($Hardware) {
  & "$tc/riscv-none-elf-gcc.exe" -march=rv32im_zicsr_zifencei -mabi=ilp32 -Os -ffreestanding -fno-builtin -fno-pic -msmall-data-limit=0 -nostdlib -nostartfiles -I bsp/include -I firmware/usb '-Wl,--no-relax' '-Wl,-T,firmware/link_app.ld' firmware/start_app.S firmware/usb/hw_status.c firmware/usb/platform.c -lgcc -o firmware/build/usb_hw_test.elf
  if($LASTEXITCODE) { throw 'Hardware diagnostic build failed' }
  & "$tc/riscv-none-elf-objcopy.exe" -O binary firmware/build/usb_hw_test.elf firmware/build/usb_hw_test.bin
  if($LASTEXITCODE) { throw 'Hardware diagnostic conversion failed' }
  return
 }
 & "$tc/riscv-none-elf-gcc.exe" -march=rv32im_zicsr_zifencei -mabi=ilp32 -Os -ffreestanding -fno-builtin -fno-pic -msmall-data-limit=0 -ffunction-sections -fdata-sections -Wall -Wextra -Wno-unused-variable -Wno-unused-parameter -nostdlib -nostartfiles -I bsp/include -I firmware/usb -I vendor/core_usb_host/sw/core '-Wl,--no-relax' '-Wl,--gc-sections' '-Wl,-T,firmware/link_app.ld' '-Wl,-Map,firmware/build/usb_test.map' firmware/start_app.S firmware/usb/main.c firmware/usb/platform.c vendor/core_usb_host/sw/core/usb_core.c vendor/core_usb_host/sw/core/usb_hw.c -lgcc -o firmware/build/usb_test.elf
 if($LASTEXITCODE) { throw 'USB application build failed' }
 & "$tc/riscv-none-elf-objcopy.exe" -O binary firmware/build/usb_test.elf firmware/build/usb_test.bin
 if($LASTEXITCODE) { throw 'USB binary conversion failed' }
 & "$tc/riscv-none-elf-size.exe" firmware/build/usb_test.elf
} finally { Pop-Location }
