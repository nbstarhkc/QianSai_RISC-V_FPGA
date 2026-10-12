adapter driver ftdi
ftdi vid_pid 0x0403 0x6011
ftdi channel 1
ftdi layout_init 0x08 0x0b
adapter speed 6000
gdb_target_description disable
transport select jtag
jtag newtap fpga_spinal bridge -expected-id 0x10660A79 -irlen 5 -ircapture 0x5 -irmask 0xF
target create fpga_spinal.cpu0 vexriscv -endian little -chain-position fpga_spinal.bridge -coreid 0 -dbgbase 0x10B80000 -work-area-phys 0xF9001000 -work-area-size 512
vexriscv readWaitCycles 40
vexriscv cpuConfigFile {C:/Users/31212/Desktop/riscv_hdmi/riscv_hdmi/scripts/cpu0.yaml}
vexriscv jtagMapping 8 8 0 1 2 2
gdb_port disabled
telnet_port disabled
tcl_port disabled
init
halt
echo "ID    [read_memory 0xf8100000 32 1]"
echo "STAT  [read_memory 0xf8100004 32 1]"
echo "SEQ   [read_memory 0xf8100038 32 1]"
echo "QID   [read_memory 0xf8100050 32 1]"
echo "QEN   [read_memory 0xf8100054 32 1]"
echo "VID   [read_memory 0xf8100100 32 1]"
shutdown
