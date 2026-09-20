$ErrorActionPreference='Stop'
Push-Location $PSScriptRoot
try {
 $env:PROCESSOR_ARCHITECTURE='AMD64'
 foreach($key in @('LM_LICENSE_FILE','MGLS_LICENSE_FILE')) {
  $v=[Environment]::GetEnvironmentVariable($key,'User')
  if($v) { [Environment]::SetEnvironmentVariable($key,$v,'Process') }
 }
 $ms='D:/modelsim_new/win64'
 if(!(Test-Path work_usb)) { & "$ms/vlib.exe" work_usb }
 & "$ms/vlog.exe" -sv -work work_usb rtl/apb_usb_cdc.v rtl/usb_gamepad_host.v rtl/usb_gamepad_auto.v rtl/usb_host_reg_io.v rtl/usb_gamepad_snapshot.v vendor/core_usb_host/src_v/usbh_host.v vendor/core_usb_host/src_v/usbh_sie.v vendor/core_usb_host/src_v/usbh_fifo.v vendor/core_usb_host/src_v/usbh_crc16.v vendor/core_usb_host/src_v/usbh_crc5.v vendor/core_usb_fs_phy/src_v/usb_fs_phy.v tests/tb_apb_usb_cdc.sv tests/tb_usb_gamepad_host.sv tests/tb_usb_gamepad_auto.sv
 if($LASTEXITCODE) { throw 'RTL compilation failed' }
 & "$ms/vlog.exe" -sv -work work_usb tests/tb_usb_gamepad_io.sv tests/tb_usb_autonomous_host.sv
 if($LASTEXITCODE) { throw 'IO test compilation failed' }
 foreach($test in @('tb_apb_usb_cdc','tb_usb_gamepad_host','tb_usb_gamepad_auto','tb_usb_gamepad_io','tb_usb_autonomous_host')) {
  $log="logs_$test.txt"
  & "$ms/vsim.exe" -c -lib work_usb $test -do 'run -all; quit -f' -l $log
  if($LASTEXITCODE -or !(Select-String -Path $log -Pattern 'PASS:') -or (Select-String -Path $log -Pattern '\*\* (Error|Fatal)')) { throw "Simulation failed: $test" }
 }
 & 'C:/Users/Eren_change/Downloads/MinGW/bin/gcc.exe' -O2 -ffunction-sections -fdata-sections -I vendor/core_usb_host/sw/core tests/test_usb_control.c vendor/core_usb_host/sw/core/usb_core.c '-Wl,--gc-sections' -o work_usb/test_usb_control.exe
 if($LASTEXITCODE) { throw 'Control test compile failed' }
 & ./work_usb/test_usb_control.exe
 if($LASTEXITCODE) { throw 'Control test failed' }
} finally { Pop-Location }
