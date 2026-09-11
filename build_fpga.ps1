$ErrorActionPreference='Stop'
Push-Location $PSScriptRoot
try {
 & .\build_firmware.ps1
 New-Item -ItemType Directory -Force logs | Out-Null
 & cmd.exe /d /c 'call "D:\Efinity\2026.1\bin\efx_run.bat" riscv_hdmi.xml --flow compile' 2>&1 | Tee-Object -FilePath logs\boot_compile.log
 if($LASTEXITCODE -ne 0) { throw 'Efinity compilation failed; inspect logs/boot_compile.log' }
 Write-Host 'FPGA image with embedded firmware is ready: outflow/riscv_hdmi.bit'
} finally { Pop-Location }
