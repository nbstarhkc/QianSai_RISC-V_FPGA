# C-only compile; refreshes only the tiny bootloader in the 64 KiB RAM templates.
$ErrorActionPreference='Stop'
$root=Split-Path $PSScriptRoot -Parent
$p=Start-Process -FilePath "$env:SystemRoot\System32\cmd.exe" -ArgumentList '/d /c scripts\build_firmware.cmd --init' -WorkingDirectory $root -Wait -PassThru -NoNewWindow
if($p.ExitCode -ne 0) { throw "Firmware build failed ($($p.ExitCode))" }
