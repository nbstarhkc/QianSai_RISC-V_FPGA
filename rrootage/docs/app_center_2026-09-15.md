# 2026-09-15：开机自启的"应用中心"（GAME CENTER）

一份 8 MiB Flash 里放三个游戏，开机进菜单选一个。**三个游戏各自的位流不动**（不合并引擎、
不改任何游戏逻辑），靠 Efinix 官方的 **internal reconfiguration（多镜像）** 切换。

工程路径 `C:\Users\Eren_change\Desktop\some_document\code\2026qs\demo_runs\rrootage_engine`。

## 1. 为什么不能"一个位流装三个应用"

三个游戏各自带自己的位流，引擎/SoC/显示都不同，一个位流跑不了另一个的 app：

| | 幸存者（riscv_hdmi） | rrootage（本工程） | 队友主线（main） |
|---|---|---|---|
| 引擎 | `blit_dma` v1（op1–4 + 批量 op5/6/7） | `blit_dma_v2`（op1–8、仿射、BG3） | `blit_dma` v1 + `sprite_cache` + `blit_queue`（AFF1） |
| 位流镜像 | 677 KB | 849 KB（开 RU 后） | 807 KB |
| 片上 RAM(OCR) | 4 KiB | 4 KiB | 64 KiB |
| 输出 | 640×480 | 640×480 | 640×360 → 720p |
| 应用落点/体积 | DDR 0x1000，244 KB + 图集 262 KB | DDR 0x1000，516 KB | DDR 0x800000，4.43 MB |

所以"在一个位流里选三个应用"必须先合并引擎（队友正在做的兼容合并工作）。
**本轮走的是另一条路：不合并，换镜像。**

## 2. 机制：官方 internal reconfiguration

- Efinity 支持把最多 **4 个位流镜像**合并进一片 Flash（`Programmer → Combine Multiple
  Images → Selectable Flash Image → Remote Update Flash Image`，命令行是
  `pgm/bin/multi_image_merger.py`）。**镜像0 在 Flash `0x0`，就是上电启动的那个（golden）。**
- 每个镜像在 Interface Designer 的 `Device Setting → Configuration → Remote Update`
  里打开 `is_remote_update_enable`，顶层设计就多出这几个口（见官方例
  `examples/helloworld-ru/helloworld0.v`）：

  ```verilog
  input  cfg_ERROR;        // 配置控制器状态（低有效，1=正常）
  output [1:0] cfg_CBSEL;  // 要加载第几个镜像（0..3）
  output cfg_CONFIG;       // 拉高 -> 器件从 Flash 自我重配置
  output cfg_ENA;          // 恒 1
  ```
- **`cfg_CBSEL` 是用户逻辑给的**，不是配置脚——所以菜单可以"直接跳到第 N 个镜像"，
  不是循环轮换。加载失败时器件会自己退回 golden（官方例程里有这条保证）。
- 合并工具按 **4 KiB 对齐紧密排列**，不做统一补齐（实测：image0 `0x0` 长 `0xCF6CE`，
  image1 `0xD0000` 长 `0xCF6CF`，镜像区共 `0x1A0000`）。

## 3. 本轮的实现

### 3.1 硬件：应用中心的寄存器 `0xb4`

`rtl/blit_dma_v2.v`（+ 根 `rtl/` 同步）新增：

| 访问 | 内容 |
|---|---|
| 写 `0xb4`（bits[31:16] 必须是 `0xB007`，否则整条忽略）| bit[1:0] = `cfg_CBSEL` 目标镜像号；bit8 = 1 拉高 `cfg_CONFIG` 触发重配置（电平保持；重配置整片复位，天然清除）|
| 读 `0xb4` | bit[1:0]=CBSEL，bit8=CONFIG，bit9=`cfg_ERROR`（1=正常）|

- `0xa4` 能力位 bit4 = 1（应用中心），`0xac` 修订号 = `0x26091504`。
- 顶层 `rtl/ddr3_example_top.v` 把 `o_boot_cbsel/o_boot_config/i_cfg_error_n` 接到
  `cfg_CBSEL/cfg_CONFIG/cfg_ERROR`，`cfg_ENA` 恒 1；`riscv_hdmi.peri.xml` 打开
  `is_remote_update_enable="true"`、控制器时钟 `core_clk`。
- **没动 SoC IP、没动 peri 的其它部分、没提频。**

### 3.2 loader：应用可以声明自己的载入地址

`board/firmware/boot.c`：

- `QBAP` 头第三个字（原来保留）变成**载入地址**，`0` = 老行为 `0x1000`。
- 应用槽偏移由编译期 `RR_BOOT_SLOT` 决定（默认 `0x380000`）：同一个 RTL 编出的不同
  镜像，各自加载自己的 app 槽，**loader 源码只有一份**。
- 开机横幅多打一行 `BOOT: hw <0xac> boot_ctr <0xb4>`，一眼看出位流版本与应用中心寄存器在位。
- 只在定义 `RR_BOOT_MAP` 时才拷 `QBM1` stage map（本工程镜像不需要）。

### 3.3 菜单 app：链接在 DDR `0xC0000`

`firmware/menu_main.c` + `firmware/link_menu.ld` + `firmware/build_menu.sh`（7.8 KB）：

- 链接在 **`0xC0000`** —— DDR 应用区（`0x1000..0xB0000`）之上、帧缓冲（`0x100000`）之下
  那段 256 KiB 空闲区。**这是关键一步**：菜单能把游戏的 app 装回 `0x1000` 再跳转，
  而不会覆盖正在执行的自己，于是"同一镜像内换应用"连重配置都不需要，也不需要任何
  跨重配置的状态位（复位后行为完全确定）。
- 画面用引擎的 SOLID 矩形 + 8×8 点阵字体（`board/tools/font8x8_basic.h`，公有领域）画，
  只在选择变化时重画到另一块帧缓冲再 present。
- 输入：板载 KEY2/KEY4=上下、KEY3=开始（与游戏标题页一致）；串口 WASD/方向 + 回车
  （桌面键盘脚本直接可用）。
- 动作两条：`K_APP` 从 Flash 槽装 app 到声明的地址再跳；`K_IMG` 写 `0xb4` 触发重配置。

### 3.4 Flash 布局

```
0x000000  合并镜像（selectable_flash_image / internal）
             image0 (CBSEL=0) = golden：应用中心菜单所在位流（RR_BOOT_SLOT=0x380000）
             image1 (CBSEL=1) = 第二个镜像（RR_BOOT_SLOT=0x390000，验证切换用）
0x1A0000  （镜像区结束）
0x380000  菜单 app   （QBAP，载入 DDR 0xC0000）
0x390000  游戏 app   （QBAP，载入 DDR 0x1000）
0x400000  幸存者图集（QBM1，本轮的板子上是它，未动）
0x7FE000  队友存档区（未动）
```

宿主工具 `tools/make_bootcenter.py`：包 QBAP（带载入地址）→ 调官方 merger 生成合并镜像
→ 打印/执行三条 `flash_tool.py write` 命令。`tools/backup_flash.py` 备份整片 Flash 作退路。

## 4. 上板验证结果

### 已验证（串口日志 + 抓帧程序化核对）

```
BOOT: on-chip loader (flash boot + UART update)
BOOT: hw 26091504 boot_ctr 00000000                       ← 新位流在位、应用中心寄存器可读
BOOT: image app app 0x00380000 len=00001fc0 -> 0x000c0000  ← loader 按 QBAP 的载入地址装菜单
[menu] GAME CENTER (boot from slot 0x00380000)
[menu] hw rev 26091504 caps 0000001f boot_ctr 00000000
[menu] draw sel=00000000 fb=0x00100000                    ← 菜单画好并 present
[menu] uart start                                          ← 串口回车被菜单收到
[menu] load app slot 0x00390000 / len=0007ddf4 -> 0x00001000 / jump 0x00001000
[rr] hw 26091504 ext 7 caps 1f id 52525033 ...             ← 游戏 app 正常启动
[rr] app fc1feafc5f6709e2 ... [rr] stage 3 mode 0 ... [rr] CAL: 60 vsync = 16718 us/vsync
```

- **菜单 → 装 app → 跳转 → 游戏**这条链完整跑通（同一镜像内换应用，不需要重配置）。
- 菜单画面用 `p` 抓帧回来（`SHOTRAW1`，1,228,800 B），程序化核对：白字标题落在
  `y 22..49`、选中项金色边框正好 `y 120..195`、底部提示 `y 408..423`，全画面只有
  设计用的 7 个调色板颜色 → 版式与代码完全一致。

### 未验证：换镜像（CBSEL/CONFIG）

菜单里写 `0xb4 = 0xB0070100`（CBSEL=0 + CONFIG）读回 `00000100` ✓ 寄存器已置位，
但**器件没有重新配置**。`outflow/riscv_hdmi.interface.csv` 显示这五个信号确实接到了
配置控制器（`required output ... cfg_CBSEL[0]/[1]、cfg_CONFIG、cfg_ENA`，`input cfg_ERROR`），
所以不是接线问题。推测 **RU 要求当前镜像本身是从 Flash 配置进来的**（官方 AN010 的例子
里四个镜像都是 Flash 启动的）。

→ 需要一次真实断电/复位来验证（见 `board/deliver_bootcenter/README.md`）。
这一步同时把工程里长期挂着的"真实断电后 FPGA 从 Flash 配置位流"一起验掉。

## 4.5 动手前必须知道的一个大坑：loader 的 RAM 初始化几何

`board/build_boot.ps1` 原来按**旧 SoC 几何**写 RAM 初始化（4 lane × 1024 word，32 位），
而本工程重新生成 SoC 后 OCR 的 RTL 是 `reg [7:0] ram_symbol0..7 [0..511]`
（**8 lane × 512 字节**，64 位）。两者写的是同名文件，一旦混写，loader 在片上 RAM 里
整段错位 —— 板上表现是**串口一行都不出**（因为 reset 向量处没有有效指令）。

本轮就踩了这个坑：跑了一次 `build_boot.ps1` 之后，连"源码完全回退到交付版"编出来的
位流也是静默的，排查了很久（时序、PnR、Flash 内容、peri 都排除了）。

**已修**：`build_boot.ps1` 改成按新几何写 8 lane × 512（`tools/ram_init_new_geom.py`
是同一件事的 python 版，它自己也写了这条警告）。判断有没有踩坑的最快办法：

```bash
git -C board show HEAD:EfxSapphireSoc.v_toplevel_system_ramA_logic_ram_symbol0.bin | wc -l   # 应为 512
wc -l board/EfxSapphireSoc.v_toplevel_system_ramA_logic_ram_symbol0.bin                      # 也应为 512
```

## 4.6 构建不可复现

同一个源码、同一 seed 编两次，位流字节不同（PnR 非确定）。所以交付的 `.bit/.hex` 要
连 sha256 一起记录，不能靠"重编一遍对比"来判断身份。另外上表里 8 MiB 的整片 Flash
备份只留在本地 `tmp/bootcenter/flash_full_raw.bin`（不入库）。

## 5. 三个游戏各自要做什么（给队友）

要进同一个菜单，每个游戏都需要**重建一次位流**，改动很小：

1. **打开 Remote Update**：Interface Designer → Device Setting → Configuration →
   Remote Update → 勾选；确认 peri.xml 里 `CONFIG_CTRL0` 的
   `is_remote_update_enable="true"`、`clock_name` 指到设计时钟。
2. **顶层加四个口并接线**：`cfg_CBSEL[1:0] / cfg_CONFIG / cfg_ENA / cfg_ERROR`，
   把它们接到一个 CPU 可写的寄存器（本工程是引擎的 `0xb4`；任何 APB 寄存器都行）。
   不接也能编译，但菜单就切不过去。
3. **app 槽改名**：把 `APP_FLASH` 指到分给你的槽（三方不能撞车：现约定 `0x390000`
   之后按游戏顺排，`0x380000` 是菜单），必要时给 QBAP 头写载入地址。
4. **位流合并**：三条位流出齐后由 `multi_image_merger.py` 合成一个文件写 `0x0`。

Flash 余量很紧，见下一节。

## 6. 容量与风险

| 项 | 大小 |
|---|---|
| 3 个镜像（含 RU 逻辑后的实测：849 KB + 677 KB + 807 KB）| ≈2.34 MB |
| 三个 app + 菜单 + 素材 | ≈5.5 MB |
| 合计 | ≈7.8 / 8.39 MB |

- **余量只剩 ~0.5 MB**，大头是队友那个 4.43 MB 的应用（其中 `effects.bin` 就 3.15 MB）。
  建议把 app 镜像压缩后再放进 Flash（loader 侧解压），或裁素材；否则任何一边长一点就爆。
- **时序余量变紧**：开 Remote Update 后 100 MHz 最终 slack 从 +1.138 ns 降到 **+0.026 ns**
  （无违例，但基本没有余量）。后续再动 RTL 要先看时序。
- 三个游戏的**应用落点会撞车**（幸存者/队友各自的 loader 写死了槽位），合并镜像时
  需要重新排槽并把各自的 loader 常量改掉——这是三方协作里最容易出错的一步。
