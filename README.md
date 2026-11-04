# RISC-V HDMI 游戏平台

本项目在 Efinix Titanium Ti60F225 上实现一套软硬件协同的 2D 图形平台。
RISC-V 软核负责游戏逻辑、输入和命令提交，FPGA 侧的 BitBlt 引擎负责图像拷贝、
纯色填充、颜色键控、Alpha 混合和仿射采样。板卡启动后进入游戏中心。

当前包含 5 款游戏：

1. Survivors Roguelike Kit
2. 雷霆战机
3. 量子爆破
4. 地牢幸存者
5. rRootage

HDMI 输出为 1280x720@60 Hz，内部渲染分辨率为 640x360。主机通过 FT4232H
的 UART 通道发送手柄状态，也可以用板载无线手柄接收器操作。

## 目录

```text
prebuilt/                  可立即部署的 FPGA 配置和应用镜像
rtl/                       DDR3、HDMI、USB、视频扫描、命令环与图形引擎 RTL
firmware/                  RISC-V 启动、驱动、渲染器和 Survivor Kit
game_center/               游戏大厅、各游戏移植、资源及资源生成脚本
art/                       字体、Kit 美术和角色源图
embedded_sw/soc/bsp/       编译所需的 SoC BSP 头文件
ip/soc/                    Sapphire SoC 生成结果与配置
vendor/                    USB 控制器、PHY 及许可证
scripts/                   构建、JTAG 部署、Flash 烧写和手柄控制工具
riscv_hdmi.xml             Efinity 工程
riscv_hdmi.peri.xml        引脚与外设约束
riscv_hdmi.sdc             时序约束
```

## 预置镜像

`prebuilt/` 中的镜像用于免综合部署；`blit.bin` 通过 JTAG 装入 DDR，
`app.flash.bin` 用于烧写 Flash 应用区。

`prebuilt/app.flash.bin` 与 `prebuilt/blit.bin` 使用同一份应用构建，
均包含 Survivor Kit 的 Flash 存档支持。

`SHA256SUMS.txt` 覆盖包内除清单自身外的全部文件。由于 Efinity 版本、生成资源和系统压缩库
可能存在差异，从源码重新构建不保证与预置镜像逐字节相同。

## 环境

硬件：

- Efinix Titanium Ti60F225 开发板
- HDMI 显示器
- FT4232H USB 调试/串口接口
- 2.4 GHz USB 无线手柄接收器（可选）

软件：

- Efinity 2026.1
- RISC-V GCC 工具链，目录中应包含 `riscv-none-elf-gcc.exe`
- Python 3.11 或更高版本
- Windows 10/11

安装 Python 依赖并设置环境变量：

```bat
python -m pip install -r requirements.txt
setx EFINITY_HOME "C:\Efinity"
setx EFINITY_RISCV_TOOLCHAIN "C:\path\to\riscv-none-elf\bin"
setx RISCV_HDMI_PORT "COM3"
```

环境变量修改后需要重新打开终端。`RISCV_HDMI_PORT` 只在打开键盘控制窗口
时使用，JTAG 编程不依赖该串口号。

## 直接部署预置镜像

连接 FT4232H 后执行：

```bat
python scripts\deploy_board.py
```

脚本优先使用 `outflow/` 和 `firmware/build/` 中刚构建的文件；这些目录不存在时
自动使用 `prebuilt/riscv_hdmi.bit` 与 `prebuilt/blit.bin`。部署过程会：

1. 通过 JTAG 装载 FPGA 配置。
2. 使用缓存安全通道把应用写入 DDR。
3. 从 DDR 完整回读并逐字节比较。
4. 启动应用。

需要指定文件时：

```bat
python scripts\deploy_board.py --bit prebuilt\riscv_hdmi.bit --image prebuilt\blit.bin
```

`app.flash.bin` 带 32 字节 Flash 头，不能传给 `--image`；JTAG DDR 装载只使用
`blit.bin`。

## 键盘控制

部署完成后执行：

```bat
Play.bat --port COM3
```

也可以在窗口内查看实时按键状态。使用 `Play.bat --load` 可先完成上面整套
JTAG 部署，再打开控制窗口。

大厅：

- `A/D`、方向键：选择游戏
- `F`、空格、`J`、手柄 A：开始
- `1` 到 `5`：快速启动对应游戏
- `Q`、手柄 Start/Back：返回

游戏内常用按键：

- `W/A/S/D` 或方向键：移动
- `F`、空格、`J` 或手柄 A：确认、攻击
- `K`、`X` 或手柄 B：副动作、暂停或模式切换
- `R`：重开
- `Q` 或手柄 Start/Back：暂停/返回大厅
- `T`：切换软件/硬件绘制

各游戏的实际按键提示会显示在大厅条目和游戏 HUD 中。

Survivor Kit 主菜单第 4 项为 `STRESS TEST`。该场景固定显示 500 个敌人，
覆盖全部 28 类并按普通波次比例补位；角色无敌且由玩家手动操作。压力场景中
按 `X`（或串口调试键 `T`）切换 CPU/硬件绘制，`DRAW OPS` 显示上一完成帧
实际提交的世界和 HUD 绘制操作总数。技能、被动和进化均已满级，因此奖励会
自动结算，不再弹出升级或宝箱选择菜单。

## 重新构建应用

只修改 C、汇编或游戏资源时执行：

```bat
python scripts\build_firmware.py
```

构建会重新生成缺失或过期的游戏资源，并输出到 `firmware/build/`：

- `blit.elf`、`blit.bin`：链接后的 RISC-V 应用
- `app.flash.bin`：带校验头的 Flash 应用镜像
- `boot.bin`、`reload.bin`：启动和 JTAG 重载辅助镜像
- `layout.json`：应用大小、基地址和 CRC

该命令不调用 Efinity 综合。构建入口会检查 SoC 的
32 KiB OCR 配置与应用链接脚本一致。

## 重新构建 FPGA

修改 RTL、引脚、时钟或 SoC 后执行：

```bat
scripts\build_fpga.cmd
```

该入口依次生成产品顶层和 Efinity
工程、刷新 OCR 启动镜像、构建应用，再运行综合、布局布线和位流生成。结果位于
`outflow/riscv_hdmi.bit` 与 `outflow/riscv_hdmi.hex`。

## 烧写 Flash

烧写预置应用和 FPGA 配置：

```bat
python scripts\flash_image.py --configuration
```

若 `outflow/` 或 `firmware/build/` 中有新构建文件，脚本优先使用新文件；否则
使用 `prebuilt/`。脚本按 0x000000 配置区、0x200000 应用区写入，并在每一步后
逐字节回读。完成后需要断电再上电，才能验证真正的冷启动流程。

仅检查现有应用区：

```bat
python scripts\flash_image.py --readback-only
```

## 应用修改入口

- 大厅与游戏逻辑：`game_center/firmware/`
- 启动、驱动和 Survivor Kit：`firmware/`
- 游戏与字体资源：`game_center/assets/`、`art/`
- 图形、视频、USB 与公共 RTL：`rtl/`
- SoC 配置与生成结果：`ip/soc/`

修改底层 RTL 后必须重新运行 FPGA 构建；只修改应用代码时重新构建应用并执行
JTAG 部署即可。

## 许可

第三方组件和素材许可见：

- `vendor/core_usb_host/LICENSE`
- `vendor/core_usb_fs_phy/LICENSE`
- `rtl/ddr3_controller/`
- `art/fonts/LICENSE-wqy.txt`
- `art/fonts/Apache-2.0.txt`
- `art/kit/LICENSE`
- `game_center/assets/art_src/*/License.txt`
