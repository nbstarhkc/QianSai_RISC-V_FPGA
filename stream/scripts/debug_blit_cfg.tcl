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
echo "STAT [read_memory 0xf8100004 32 1] SEQ [read_memory 0xf8100038 32 1]"
echo "op   [read_memory 0xf810000c 32 1]"
echo "src  [read_memory 0xf8100010 32 1]"
echo "dst  [read_memory 0xf8100014 32 1]"
echo "w    [read_memory 0xf8100018 32 1]"
echo "h    [read_memory 0xf810001c 32 1]"
echo "ss   [read_memory 0xf8100020 32 1]"
echo "ds   [read_memory 0xf8100024 32 1]"
echo "col  [read_memory 0xf8100028 32 1]"
echo "key  [read_memory 0xf8100040 32 1]"
echo "flg  [read_memory 0xf8100044 32 1]"
echo "cap  [read_memory 0xf8100048 32 1]"
echo "err  [read_memory 0xf8100034 32 1]"
echo "cyc  [read_memory 0xf810002c 32 1]"
echo "px   [read_memory 0xf8100030 32 1]"
shutdown
