param([switch]$SkipInterface)
$ErrorActionPreference='Stop'
Push-Location $PSScriptRoot
try {
 $env:PROCESSOR_ARCHITECTURE='AMD64'
 $python='C:/Users/Eren_change/.cache/codex-runtimes/codex-primary-runtime/dependencies/python/python.exe'
 & ./build_boot.ps1 -Define '-DRR_BOOT_SLOT=0x380000u'
 & ./build_usb.ps1 -Hardware
 if (!$SkipInterface) {
  & $python tools/configure_usb.py
  if ($LASTEXITCODE) { throw 'USB project generation failed' }
  cmd.exe /d /c 'call "D:\Efinity\2026.1\bin\setup.bat" >nul 2>&1 && call "D:\Efinity\2026.1\bin\efx_run.bat" usb_gamepad.xml --flow interface'
  if ($LASTEXITCODE) { throw 'USB interface generation failed' }
 }
 & $python tools/usb_constraints.py
 if ($LASTEXITCODE) { throw 'USB timing constraint generation failed' }
 foreach ($flow in @('map','pnr','pgm')) {
  cmd.exe /d /c "call D:\Efinity\2026.1\bin\setup.bat >nul 2>&1 && call D:\Efinity\2026.1\bin\efx_run.bat usb_gamepad.xml --flow $flow"
  if ($LASTEXITCODE) { throw "USB FPGA build failed: $flow" }
 }
} finally { Pop-Location }
