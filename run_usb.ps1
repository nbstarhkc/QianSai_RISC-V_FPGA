param([string]$Port='COM11', [int]$Seconds=20)
$ErrorActionPreference='Stop'
& "$PSScriptRoot/run_usb_game.ps1" -Port $Port -Seconds $Seconds -HardwareTest
