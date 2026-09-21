# FPGA USB 手柄接入（WHEELTEC 接收器）

手柄模块来自协作者分支 `origin/feature/usb-gamepad`（提交 `d37fbb1`）。
该分支自建了一个独立工程 `usb_gamepad.xml`；本轮把它合并进
`riscv_hdmi.xml` / `riscv_hdmi.peri.xml` / `riscv_hdmi.sdc`，固件侧并入共享输入层，
因此大厅和五款游戏同时获得手柄输入，原 `Play.bat` 键盘协议不变。

## 硬件与接线

| 接收器线 | J28 | FPGA | 引脚 |
| --- | ---: | --- | --- |
| 红 5 V | 3 | — | 供电 |
| 黑 GND | 5 | — | 地 |
| 绿 D+ | 32 | `usb_dp` | GPIOL_11（ball C5） |
| 白 D- | 34 | `usb_dm` | GPIOL_09（ball A4） |

GPIO 配置为 3.3 V LVCMOS、inout、weak pulldown、4 mA 驱动；D+/D- 的输出使能
由软 PHY 的 `usb_tx_oen_o` 控制。USB 时钟由新的 `pll_usb`（PLL_BL0，25 MHz 参考
×96 反馈 = 2.4 GHz VCO，/50 = 48 MHz）提供，`usb_clk48` 与 core/HDMI/DDR 时钟
异步，SDC 已加入时钟组、输入 false path 与输出延迟预算。该接法沿用协作者已通电
验证的接线，但没有做 USB 电气一致性认证，不能当作通用 PHY。

## 合并内容

RTL（加入 `riscv_hdmi.xml`，`rtl/ddr3_example_top.v` 例化）：
`rtl/usb_gamepad_host.v`、`rtl/usb_gamepad_auto.v`、`rtl/usb_host_reg_io.v`、
`rtl/usb_gamepad_snapshot.v`、`rtl/apb_usb_cdc.v`，以及
`vendor/core_usb_host/src_v/`（USB 1.1 主机）与
`vendor/core_usb_fs_phy/src_v/usb_fs_phy.v`（软 PHY）。

- **APB 页必须换到 0x04**：独立工程用 `0xF8100200`，而本 SoC 的 `8'h02` 是 PER1
  性能计数器、`8'h03` 是向量加速器。现在 `usb_select = paddr[15:8]==8'h04`，
  并在读数据/错误/ready 优先级中加入 USB，同时把 blit 的片选排除 `usb_select`
  与 `math_select`（后者是既有隐患：KVEC 写入此前也会打到 blit 寄存器）。
- 应用侧头文件 `firmware/usb_gamepad.h` 的基址同步改为 `0xF8100400`，
  并在已定义 `REG()` 时复用它，这样板端与主机测试用同一套访问路径。
- 寄存器只读：`0x80` 状态、`0x84` 报告数、`0x88` 错误数、`0x8C` 原始按键、
  `0x90/0x94` 摇杆、`0x98` 配置/扳机、`0xFC` 标识 `PAD2`。

固件（`game_center/firmware/gc_common.c`）：

- `gc_poll()` 每帧多读一次快照，把方向位并入 `pad`，把 A 上升沿并入 `rise`，
  与 UART 键、板载按键、`*`+掩码协议完全同样的语义；A 用硬件 16 位上升沿计数器
  比较，短按不会丢，长按不会连跳。
- `PAD2` 标识不匹配（旧 FPGA、没有该外设）时不参与输入；接收器断线、100 ms 无
  有效报告时清空方向与按键；重新枚举会把硬件计数器清零，因此链路断开时丢弃旧
  计数锁存值，避免重连变成一次"幻影确认"。
- `gc_reset_input()` 重新锁存计数；报告里新增 `pad=<报告数>/<错误数>` 与
  `pst=<0x80 快照>`，启动自检打印 `usb_pad=`。这些是唯一的额外外设读，且只在
  每帧/每份报告发生一次。

许可：`vendor/core_usb_host` 为 **GPL-3.0**、`vendor/core_usb_fs_phy` 为
**LGPL-2.1**（各自目录保留 LICENSE 与 README）。本仓库是私有仓库，但把 GPL 代码
并入分布镜像会影响再分发条款；如需对外发布，必须先确认这条。

## 验证

主机与仿真：

```powershell
python scripts/test_usb.py                 # 5 个 USB RTL 测试（Icarus）
wsl --cd /mnt/c/Users/31212/Desktop/riscv_hdmi/riscv_hdmi --exec python3 scripts/test_game_center.py
```

- `tests/tb_apb_usb_cdc.sv`、`tb_usb_gamepad_host.sv`、`tb_usb_gamepad_auto.sv`、
  `tb_usb_gamepad_io.sv`、`tb_usb_autonomous_host.sv` 全部 PASS（自主枚举、方向
  死区、A 短按/长按、重复 DATA、CRC/NAK、断线重连、CDC 快照）。协作者用
  ModelSim 跑这五项；本轮改用工程既有的 Icarus 门（`-g2012`）。
- `tests/test_gc_common.c` 新增手柄用例：标识不匹配忽略、方向位、A 计数器一次性
  确认、断线清位、重连不产生幻影 A 确认。ASan/UBSan 下全部通过。

综合与上板：

- `scripts/build_fpga.cmd` 的 map/interface/pnr/pgm 全 PASS：XLR 44 186/60 800
  （72.67%）、Memory Blocks **240/256**（USB 主机不占块 RAM）、DSP 36/160；
  core_clk setup +2.286 ns / hold +0.026 ns，usb_clk48 setup +11.070 ns /
  hold +0.090 ns。FPGA 已 JTAG 配置（bit SHA-256
  `89a91752f1fcaa0c04231fcbd8ac33cd04bbe00779b5bb1bc956221f7bda907a`）。
- 引脚表确认 `usb_dm=GPIOL_09(A4)`、`usb_dp=GPIOL_11(C5)`，均 3.3 V LVCMOS。
- 新固件上板启动自检通过并打印 `usb_pad=00000001` ⇒ APB 页应答 `PAD2`，
  PLL/时钟域/寄存器通路可用；大厅与游戏的报告里都能读到 `pad=`/`pst=`。
- **接收器当前未上线**：`pst=00001000`，即 USB 状态机停在 16（DELAY）并反复回到
  ATTACH 重试，`value[1:0]!=1` 表示 D+/D- 上看不到设备上拉，报告数与错误数都是 0。
  这不是固件故障：主机、PHY、时钟、寄存器都在跑，只是总线上没有设备。
  需要现场确认 J28 的 5 V/GND/D+/D- 四根线（含 D+/D- 是否接反）后再复测。
  物理摇杆/按键操作也必须由人操作确认，本轮没有伪造这部分。

复测命令：`python scripts/test_gamepad_board.py`（要求接收器已接好；它检查报告中
`pad` 计数递增且错误数保持 0）。

## 边界

- 该主机是固定 VID `045E` / PID `028E`、EP1 中断、2 ms 轮询的专用实现，
  不是通用 HID/USB 驱动，换接收器必须改 `rtl/usb_gamepad_auto.v` 并补测试。
- 本轮未写应用/配置 Flash：断电后仍启动旧 Flash 版本（且旧 FPGA 没有该外设）。
- 未做 USB 电气一致性、长线缆、热插拔寿命与多设备并发测试。
