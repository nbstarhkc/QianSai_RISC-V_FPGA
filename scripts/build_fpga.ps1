# Full build: firmware first, then the Efinity compile flow that embeds it in the bitstream.
# Requires EFINITY_HOME = the Efinity install root (the directory containing bin\efx_run.bat).
$ErrorActionPreference='Stop'
if(-not $env:EFINITY_HOME) { throw 'EFINITY_HOME is not set; point it at your Efinity install root (the directory containing bin\efx_run.bat)' }
$root=Split-Path $PSScriptRoot -Parent
Push-Location $root
try {
 & (Join-Path $PSScriptRoot 'build_firmware.ps1')
 New-Item -ItemType Directory -Force logs | Out-Null
 $setup=Join-Path $env:EFINITY_HOME 'bin\setup.bat'
 $efxRun=Join-Path $env:EFINITY_HOME 'bin\efx_run.bat'
 & cmd.exe /d /c ('call "{0}" && call "{1}" riscv_hdmi.xml --flow compile' -f $setup,$efxRun) 2>&1 | Tee-Object -FilePath logs\boot_compile.log
 if($LASTEXITCODE -ne 0) { throw 'Efinity compilation failed; inspect logs/boot_compile.log' }
 Write-Host 'FPGA image with embedded firmware is ready: outflow/riscv_hdmi.bit'
} finally { Pop-Location }
