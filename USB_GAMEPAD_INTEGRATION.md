# USB 手柄模块接入说明

> **本工程（riscv_hdmi 游戏中心）已并入此模块，并做了两处必要改动：**
> APB 窗口从 `0xF8100200`（本 SoC 的 PER1 页）移到 **`0xF8100400`**，
> 且顶层同时把 blit 片选排除 USB/math 页；`firmware/usb_gamepad.h` 的基址
> 已同步，输入并入共享 `gc_poll()`。实际改动、综合与板测结果见
> [game_center/docs/usb-gamepad-20260920.md](game_center/docs/usb-gamepad-20260920.md)。
> 下面的独立工程步骤（`usb_gamepad.xml`）只描述原始分支，不要再照抄地址。

这份提交提供一个在 FPGA 内自主运行的 USB Full-Speed 主机，面向现有
WHEELTEC 2.4 GHz 接收器。RISC-V 不参与 USB 枚举、轮询、CRC、DATA toggle
或数据包解析；游戏每帧只读取一次 APB 快照即可获得方向和按键状态。

## 接线

使用 EL_001_REV2.0 子卡 J28，四根线保持以下连接：

| 接收器线 | J28 | FPGA 信号 |
| --- | ---: | --- |
| 红色 5 V | 3 | 供电 |
| 黑色 GND | 5 | 地 |
| 绿色 D+ | 32 | `usb_dp` / GPIOL_11 |
| 白色 D- | 34 | `usb_dm` / GPIOL_09 |

本工程使用 GPIO 内部 `weak pulldown`、4 mA 输出驱动。该接法已经在这只接收器上
验证过，但它不是经过 USB 电气一致性认证的通用 PHY。不要把 D+、D- 接到普通
1.8 V GPIO，也不要给接收器重复外加 5 V。

接收器黄灯常亮表示无线手柄已经和接收器配对；FPGA 上电后还需等待硬件完成枚举。

## FPGA 工程文件

将下面文件加入工程：

- `rtl/usb_gamepad_host.v`
- `rtl/usb_gamepad_auto.v`
- `rtl/usb_host_reg_io.v`
- `rtl/usb_gamepad_snapshot.v`
- `rtl/apb_usb_cdc.v`
- `vendor/core_usb_host/src_v/` 中的 USB 主机 RTL
- `vendor/core_usb_fs_phy/src_v/usb_fs_phy.v`

`usb_gamepad.xml`、`usb_gamepad.peri.xml`、`usb_gamepad.sdc` 是已经生成好的
Efinity 工程配置。若手动合并到同伴的工程，需要把顶层增加以下端口，并例化
`usb_gamepad_host`：

```verilog
input  usb_clk48, usb_locked, usb_dp_in, usb_dm_in;
output usb_dp_out, usb_dm_out, usb_dp_oe, usb_dm_oe;
```

把 USB APB 窗口放在 `0xF8100200`，即 APB 地址高字节为 `8'h02`；不要让
blit、video 或其他 APB 从设备同时响应这个窗口。`usb_dp_oe` 和 `usb_dm_oe`
必须同时连接到 D+/D- GPIO 的输出使能。

`tools/configure_usb.py` 会从原始工程生成带 USB PLL 的 `usb_gamepad.xml` 和
`usb_gamepad.peri.xml`。USB 时钟为 48 MHz，时钟域与 100 MHz core/APB 异步。

## 游戏侧 API

可直接包含 `firmware/usb_gamepad.h`。常量和内联读取函数只依赖 `stdint.h`，
不会引入 USB 驱动。建议在每个渲染帧调用一次：

```c
uint32_t state = usb_gamepad_state();
if (state & USB_GAMEPAD_VALID) {
    int dx = ((state & USB_GAMEPAD_RIGHT) != 0) -
             ((state & USB_GAMEPAD_LEFT) != 0);
    int dy = ((state & USB_GAMEPAD_DOWN) != 0) -
             ((state & USB_GAMEPAD_UP) != 0);
    uint16_t a_count = USB_GAMEPAD_A_COUNT(state);
    /* dx/dy: 菜单或角色移动；a_count 变化: 一次确认事件 */
}
```

`USB_GAMEPAD_ID` 应读到 `0x50414432`（ASCII `PAD2`）后再启用输入。刚上电、
接收器断开或 100 ms 没有有效报告时，`VALID` 会清零，方向和按键也会清零。
因此游戏必须在 `VALID=0` 时清除自己的移动状态。

`A_COUNT` 是 16 位上升沿计数器。比较本帧和上帧的计数值即可得到一次性确认，
不会因为手柄持续按住 A 而在每帧重复触发。初始化时应先读取一次并丢弃旧计数。

寄存器布局：

| 偏移 | 内容 |
| ---: | --- |
| `0x80` | bit0 `VALID`；bit1/2 左/右；bit3/4 上/下；bit5 A 按住；bit15:8 硬件状态；bit31:16 A 上升沿计数 |
| `0x84` | 成功接收的 32 字节报告数 |
| `0x88` | 传输/恢复错误数 |
| `0x8C` | 原始 Xbox 兼容按钮位图 |
| `0x90` | `LY:LX`，两个有符号 16 位摇杆值 |
| `0x94` | `RY:RX`，两个有符号 16 位摇杆值 |
| `0x98` | bit17 已配置，bit16 数据有效，bit15:8 LT，bit7:0 RT |
| `0xFC` | 固定标识 `PAD2` |

硬件按左摇杆阈值 8192 吸合、4096 释放，并把 D-pad 方向并入方向位。
当前接收器识别为 VID `045E`、PID `028E`、EP1 中断输入、2 ms 轮询周期，
这是固定设备配置，不是通用 USB HID 驱动。

## 构建和验证

在本目录执行：

```powershell
./test_usb.ps1
./build_usb_fpga.ps1
```

五个 RTL 测试覆盖枚举、方向迟滞、A 短按/长按、重复 DATA、CRC/NAK、断开重连、
AXI 独立 AW/W 握手、跨时钟快照和真实上游 USB 主机/PHY 连接。默认
`AUTONOMOUS=1`；旧的 CPU 原始寄存器诊断仅用于仿真时显式设为 `AUTONOMOUS=0`。

临时上板使用 JTAG/DDR，不需要写 Flash。构建出的位流是
`outflow/usb_gamepad.bit`。接收器工作状态可由 `0x84`、`0x88` 观察；正常时
报告计数持续增加、错误计数保持为 0。

## 使用边界

这份 RTL 针对已经确认的 WHEELTEC 接收器协议，未实现通用设备描述符遍历，
也不支持低速 USB 设备。若更换接收器，需要重新确认 VID/PID、EP0 长度、配置值、
中断端点、报告格式和轮询周期，再修改 `usb_gamepad_auto.v` 并补充测试。
