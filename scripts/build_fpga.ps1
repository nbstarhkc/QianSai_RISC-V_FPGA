# Use only for RTL/IP/pin/clock changes. The application is loaded separately.
$ErrorActionPreference='Stop'
$root=Split-Path $PSScriptRoot -Parent
$p=Start-Process -FilePath "$env:SystemRoot\System32\cmd.exe" -ArgumentList '/d /c scripts\build_fpga.cmd' -WorkingDirectory $root -Wait -PassThru -NoNewWindow
if($p.ExitCode -ne 0) { throw "FPGA build failed ($($p.ExitCode)); see outflow reports" }
