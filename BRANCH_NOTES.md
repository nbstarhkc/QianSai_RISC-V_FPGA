# 分支说明：game/quantum-thunder

本分支是 `main` 的**并行实现**，不是 `main` 的延续。两者从同一个 `riscv_hdmi` 基础各自演进，
没有共同提交历史，请勿直接 `git merge`。

## 与 main 的关键不兼容点

| 项 | `main` | 本分支 |
| --- | --- | --- |
| 片内 RAM | `ip/soc` 的 `OCRSize = 131072`（128 KiB），`link.ld` 128K | `OCRSize = 4096`（4 KiB），`link.ld` 3K |
| 程序怎么跑 | 直接跑在片内 RAM | 片内只放 UART bootloader，应用链接到 DDR `0x1000`，串口灌入；另有 SPI Flash 启动 |
| `blit_dma.v` 的 op | op=3 = Alpha 混合（颜色键控搭 `flags` bit0） | **op=3 = 颜色键控，op=4 = Alpha**（读回真实目标像素） |
| 引擎结构 | 单状态机，32 字 FIFO，burst ≤32 拍 | 读/写引擎分离 + ping-pong 块缓冲（512 word ×2），burst ≤256 拍 |
| 寄存器 | `0x40` key、`0x44` flags | `0x40` key、`0x44` alpha |
| 脚本 | `scripts/`，读 `EFINITY_HOME` 环境变量 | 工程根平铺，路径硬编码 `D:\Efinity\...` |
| `auto_instantiation` | `off`（为修调试器向导报错而设） | `on` |

**`0x0c` 寄存器写 3 在两版里是两个不同的操作。** RTL 与固件必须成套使用：把本分支的
`rtl/` 配 `main` 的固件（或反之）会综合通过、能上板，但画面全错。

## 本分支多出来的部分

- `rtl/pixel_operator.v`：3 级流水的 ARGB8888 实体/拷贝/颜色键/Alpha 唯一实现（DSP24 用上 A/B 输入寄存器）
- `firmware/boot.c` + `start_app.S` + `link_app.ld` + `send_app.py` + `flash_tool.py`：UART / SPI Flash 双启动，
  换游戏不需要重新综合
- 三款游戏移植：`firmware/shmup.c`（自写竖版射击）、`firmware/vsurv.c`、`game/`（Tigermoth 原生逻辑）、
  `qb/` + `firmware/hal/`（quantum-burst）
- `riscv_hdmi.peri.xml` 接入板上 3 个物理按键（`key_i[2:0]` = `GPIOR_22` / `GPIOR_21` / `GPIOL_03`）
- `tests/tb_blit_dma.sv`、`tb_pixel_operator.sv`、`DATAFLOW_ARCHITECTURE.md`、`tools/` 素材流水线

## 素材来源与授权

- `art_src/qb_src_art/`：Kenney《Space Shooter Extension》，**CC0**（含 `License.txt`）
- `art_src/vs_src_art/`：Kenney《Topdown Shooter》，**CC0**
- `qb/`：devpow112/quantum-burst，**MIT**
- Tigermoth 的公开精灵表与关卡数据对不上，`game/assets/` 为占位图（见 `README.md`）

`tools/make_shmup_assets.py` 与 `tools/make_vsurv_assets.py` 原先从工程外的 `../../qb_src_art`、
`../../vs_src_art` 取源图；本分支已加入 `art_src/` 的兼容查找路径，克隆后可直接重新生成图集。

## 与赛题二的对照

基础 6 项中 5 项具备；**缺"在屏上对比纯 CPU 与硬件加速帧率"**（`main` 的 HUD 有 `HW:` / `SW:` / `ELEM:`）。
高阶 3 项（Alpha 混合、颜色键控、高负载互动 Demo）均已实现，物理按键可脱离 PC 操作；
但帧率 53 fps（shmup）/ 59.5 fps（quantum-burst），未到严格 60，且同屏元素极限未做量化主线。
严格 60 Hz 需把 `pll_hdmi` 从 25.000 MHz 改为 25.175 MHz。

## 入库边界（请注意）

- **已排除**：`/ip/soc/embedded_sw/`（IP 生成时附带的 BSP 副本，与工程根的 `embedded_sw/` 重复，
  433 个文件 / 约 15.7 万行）、`firmware/build/`、`outflow/`、`work*/`、`ooc/`、`logs/`、`tests/work*/`。
  文件仍在磁盘上，只是不入库。
- **`rtl/` 里保留了 22 个 `main` 已删除的死代码**（`Ddr_Read.v`、`Ddr_Write.v`、`rtl/memory_test/`、
  `efx_fifo_v2.3/`、`axi_upsizer.v`、`define.v` 等）。它们在 `riscv_hdmi.xml` 的编译清单之外、无模块引用，
  是 `main` 的 `fdd3277` 清理过的对象。本分支保留是为不改动本地工作区；要跟随 `main` 清掉可执行：

  ```bash
  git rm -r --cached rtl/memory_test rtl/common/Ddr_Read.v rtl/common/Ddr_Write.v \
      rtl/common/efx_fifo_v2.3 rtl/ddr3_controller/axi4_bus_ctl/axi_upsizer.v \
      rtl/ddr3_controller/common/simple_dual_port_ram.v rtl/define.v
  ```
- **已加入**：`.gitattributes` 把 `*.bin/*.hex/*.png` 等按二进制比对——否则 12 个 RAM 初始化文件
  （一位一行）会把与 `main` 的 diff 撑到 38 万行。
- 工程根的 `tmp_*.py`、`_ports.py`、`_uartspeed.py` 等调试草稿也在本分支里，可按需清理。
