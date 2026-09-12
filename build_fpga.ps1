$ErrorActionPreference='Stop'
Push-Location $PSScriptRoot
try {
# The bitstream now embeds the UART bootloader; the application is built with
# build_app.ps1 and sent over the serial port (no FPGA recompile per app change).
 & .\build_boot.ps1
 New-Item -ItemType Directory -Force logs | Out-Null
 & cmd.exe /d /c 'call "D:\Efinity\2026.1\bin\efx_run.bat" riscv_hdmi.xml --flow compile' 2>&1 | Tee-Object -FilePath logs\boot_compile.log
 if($LASTEXITCODE -ne 0) { throw 'Efinity compilation failed; inspect logs/boot_compile.log' }
 Write-Host 'FPGA image with embedded UART bootloader is ready: outflow/riscv_hdmi.bit'
} finally { Pop-Location }
