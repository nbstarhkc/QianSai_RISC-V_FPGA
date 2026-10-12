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
echo "before STAT [read_memory 0xf8100004 32 1] SEQ [read_memory 0xf8100038 32 1]"
# wait idle
for {set i 0} {$i < 50} {incr i} {
 set st [lindex [read_memory 0xf8100004 32 1] 0]
 if {($st & 1) == 0} {break}
 sleep 20
}
echo "idle? STAT [read_memory 0xf8100004 32 1] i=$i"
# op=1 fill, dst=0x00200000, w=8, h=2, ds=256, color=0xff112233
write_memory 0xf810000c 32 {1}
write_memory 0xf8100014 32 {0x00200000}
write_memory 0xf8100018 32 {8}
write_memory 0xf810001c 32 {2}
write_memory 0xf8100024 32 {256}
write_memory 0xf8100028 32 {0xff112233}
write_memory 0xf8100044 32 {0}
write_memory 0xf8100008 32 {1}
for {set i 0} {$i < 80} {incr i} {
 set st [lindex [read_memory 0xf8100004 32 1] 0]
 if {($st & 2) != 0} {break}
 sleep 20
}
echo "after fill STAT [read_memory 0xf8100004 32 1] SEQ [read_memory 0xf8100038 32 1] i=$i"
echo "err [read_memory 0xf8100034 32 1] cyc [read_memory 0xf810002c 32 1] px [read_memory 0xf8100030 32 1]"
shutdown
