# 开机游戏中心（Game Center）——五合一

开发板开机后直接进入游戏中心：左边是五款游戏的列表与 `F 开始` 按钮，右边是**选中游戏在板上
实拍的运行画面**（320×180 全彩截屏，不是手绘色块）、名称、类型与说明，按 `F` 进入游戏，
按 `Q` 返回游戏中心（Kit 需先退到自己的主菜单）。五款游戏共用同一套 RTL 与同一个固件镜像
（`firmware/build/blit.bin`），不重新烧写、不重启 CPU。

| 序号 | 游戏 | 来源支线 | 画面 |
| :---: | :--- | :--- | :--- |
| 01 | 幸存者 1.7 移植版（肉鸽生存） | `main` 的 Kit 1.7 | 384 敌人、2.5D 仿射缩放、中文界面 |
| 02 | 雷霆战机（竖版射击） | `game/quantum-thunder` 的 `shmup.c` | Kenney CC0 图集、颜色键控贴图、陨石与首领 |
| 03 | 量子爆破（卷轴飞行） | `game/quantum-thunder` 的 `qb/`（原版源码） | LOGO→标题→游戏流程、星云卷轴、追踪水雷与惯性飞船 |
| 04 | 地牢幸存者（地牢探索） | `game/vampire-survivors` 的 `ecs.c` | 幽灵围杀、弹射飞刀、经验宝石、升级二选一 |
| 05 | rRootage | `game/rrootage` 的 `sim/` | 40 关卡、NORMAL/PSY/IKA/GW、几何 Boss、激光与原版弹幕 |

rRootage 接入、跨游戏内存审查与验证见 [接入记录](docs/rrootage-integration.md)。
大厅 `1–5` 快速启动；rRootage 的 F 为模式主键（NORMAL/PSY 射击、IKA 换色、GW 反射），
K 在标题内切模式，R 重开当前关，T 返回选关，Q 返回大厅。

## 按键

| 按键 | 大厅 | 游戏中 |
| --- | --- | --- |
| A / D、方向键 | 选择游戏 | 移动 / 转向 |
| F、空格 | 启动选中的游戏 | 确认 / 开火 / 重开 |
| Q | —— | 返回游戏中心（Kit 先回自己的主菜单） |
| ESC | 关闭电脑控制窗口 | 关闭电脑控制窗口 |
| 开发板 Key0 / Key1 / Key2 | 上一个 / 下一个 / 启动 | 左 / 右 / 开火 |

> Kit 游戏中 `Q` 在战斗里仍是暂停；退回 Kit 自己的主菜单后再按 `Q` 即回到游戏中心。
> 其余四款游戏随时按 `Q` 直接返回。

## 这一版修掉了什么

### 第三轮（2026-09-19 深夜）：另外三款游戏换成支线原版

上一轮虽然把支线的逻辑搬了进来，但 **量子爆破仍是重写的几何版**（`game_qb.c`），而且
雷霆战机/地牢幸存者绕过主固件的 present 协议自己翻页，导致从游戏按 `Q` 回大厅时直接
`FAIL=5` 停机——镜像编译也早就断了（hot 段溢出 320 B，板上跑的一直是旧的重写版）。
本轮把这三条都修掉：

1. **量子爆破改为支线原版移植**：`game_center/firmware/qb/` 下是支线 `qb/src`、`qb/inc`
   的原文件（MIT，(c) Devon Powell，只加了 3 处标注清楚的移植补丁：入口改成可调用函数、
   `isGameState()`/菜单循环响应退出请求），新的 `qb_hal.c` 把 SGDK 接口接到 main 的引擎上。
   支线那 2.5 MiB 的 1664×384 关卡图在 main 的 5 MiB 小窗口里放不下，所以改为
   **8 位列主序索引面 + Z_FIXED 压缩（13.7 KiB）**，运行时展开到 `.gcram`，再用 FB2 里
   一个 **576 列 ARGB 环形缓冲**（每帧按相机位置增量补列）供 320×224 窗口一条 COPY 取用。
2. **雷霆战机/地牢幸存者改走 `present()`**：两者原先自己写 `V(8)/V(12)`，`present_active`
   状态就再也没人更新，下一次 `present_wait()`（回大厅、JTAG hold）必然 `FAIL=5`。现在
   雷霆战机暂时关掉三缓冲用双缓冲 present（FB2 留给量子爆破的环），地牢幸存者用驱动返回的
   下一帧缓冲驱动它自己的三缓冲轮转。
3. **`.gcram_bss` 必须显式清零**：上一轮把这几个游戏的零初始化静态变量搬进新段
   `.gcram_bss`，但 `boot_init()` 只清 `.gcram`，于是量子爆破的堆头指针开局是 DDR 垃圾值，
   `createPlayer()` 拿到坏指针，`getActorPositionY(NULL)` 访问地址 `0x4` 触发 CPU 异常停机。
   `boot_init()` 现在清零 `__gcram_bss_start..__gcram_end` 整段。
4. **雷霆战机的背景每次启动都要重画**：它的星空背景放在 FB2，而 FB2 同时是大厅的第三个
   帧缓冲，缓存下来的背景里混进了大厅"正在加载"卡片，实体会把那张卡片当背景复制回来。
5. **RTL 的 DMA 目的窗口从 `0x00500000` 放宽到 `0x00800000`**（`rtl/blit_dma.v`）：地牢
   幸存者的两张 640×360 地图窗口在 `0x00600000/0x006E1000`，旧窗口会被引擎判非法丢弃，
   那样地牢只有黑屏。已重新综合/布线/pgm 并 JTAG 加载新 bit；`tests/tb_affine_bridge.sv`
   与 `tests/tb_tile_render.sv` 的"目的越界"探针同步改到新边界。

第一版 `game_center/` 是独立重写的一套驱动，问题不是画风而是根本没显示，根因有四条；第二轮又
补掉了预览与排版的问题，全部已修：

1. **DMA 未完成时写文字 → 所有文字被擦掉。** 旧 HAL 把填充命令排进队列后立刻用 CPU 写字符，
   在途的 DMA 随后覆盖同一片显存，所以屏幕上只剩纯色矩形。现在沿用 Kit 已验证的两遍协议：
   `ui_geom_begin()` 提交几何 → `ui_text_begin()` 先等引擎排空再写字形 → `ui_end()` fence。
2. **雷霆战机图集放在了引擎读不到的地址。** `COPY`/`BLEND` 的源必须在 DMA 窗口
   `0x00100000..0x004FFFFF` 内，旧版把 90 KiB 图集链在 `0x00800000` 之后，每一条精灵命令都被
   硬件判非法并丢弃。现在启动时一次性复制到 `0x003E0000`。
3. **Kit 游戏根本没有被链接进去。** 旧版只用 `GAME_CENTER_STANDALONE` 编译了一个 20×20 方块。
   现在大厅直接调用正式的 Kit 主循环，384 敌人、仿射、中文菜单全部保留。
4. **`.gcram` 是 NOLOAD，开机全是垃圾值。** 现在 `boot_init()` 显式清零该区域，
   大厅选择、游戏状态、星空都从确定值开始。
5. **预览是手绘色块，不是游戏画面。** 旧 `hub.c` 的 `art0..art3` 用矩形拼“海报”，
   而 `make_previews.py` 生成的真实截图表根本没进编译（`scripts/build_firmware.py` 的源列表里没有），
   `assets/previews/*.bmp` 四张还都是同一张 Kit 选关画面（旧抓图脚本按键时序错位）。
   现在预览是四张板上实拍、编进固件的 320×180 全彩截图，见下面「预览图流水线」。
6. **标题/游戏名把 16×16 字库放大 2×/4×，复杂汉字糊成一团。** 现在标题和列表名走
   `draw_text_big()`（32×32 字库，标题 2×、名字 1×），字形清晰、比例正确。
7. **JTAG 抓帧会把渲染引擎卡死。** 暂停 CPU 时引擎仍在发 AXI 事务，与调试口争 DDR 会丢响应，
   表现为 `FAIL=00000008`（环形队列槽位等待超时）且只能重载固件。现在抓帧前先发 `%`，
   固件排空引擎、`present_wait()`、打印 `GC hold` 后空转，主机 dump 完按任意键放行。

移植时还修掉了几处支线里的原始缺陷，例如雷霆战机的自机 y 坐标被写成 400（屏幕高 360，
自机永远在屏幕外）。

## 中文

- `game_center/locale/zh_gc.json` 收录大厅与三款移植游戏的 56 条界面翻译，
  已合并进 `firmware/locale/zh_CN.json`（共 161 条）。
- `python scripts/build_font.py` 按翻译表重新生成 `firmware/locale/font_zh.c`：
  当前 **277 个汉字**，16×16 点阵，纹理在 DDR（每个字 1 KiB）。
- 大厅标题与游戏名走 `draw_text_big()`：32×32 字库，标题 2×（汉字 64×64）、名字 1×
  （汉字 32×32），一个汉字一条仿射描述符，像素对齐且与 CPU 参考渲染逐位一致。
  字库只收录大厅标题与四款游戏名（17 字），改标题要同时改 `scripts/build_font.py` 的
  `BIG_TEXTS` 再重跑 `build_font.py`。
- `ui_label()` 走 `localize()`：有翻译显示中文，没有翻译的字符串按 ASCII 原样显示，
  所以状态灯（`AFF1`/`VEC1`/`RING`/`RDP2`）保持英文。

## 预览图流水线

大厅右侧的截图来自板子本身，重做一次只要三条命令（板子停在任意界面都行）：

```powershell
python game_center/scripts/capture_previews.py   # 驱动五款游戏各跑一段，实拍 640x360 全彩帧
python game_center/scripts/make_previews.py      # 缩到 320x180 + 每图 256 色调色板 + 压缩
python scripts/build_firmware.py                 # 重新编译，预览表编进镜像
python game_center/scripts/check_previews.py     # 可选：无板子时校验预览表能正确解压
```

几个不能随便改的点：

- **为什么要压缩**：`firmware/link.ld` 的 DDR 段就是仿射引擎能读的 5 MiB 窗口，
  `.text/.rodata/.ddr_bss` 加起来只剩约 57 KiB 余量。四张 320×180 的 8 位索引面原始
  230 400 B，会直接 `region ddr overflowed by 177472 bytes`；用 zlib `Z_FIXED` 原始
  deflate 压完只有 23 505 B。
- **解码器只认两种块**：`hub.c` 里的 inflate 只实现 stored 与 fixed Huffman 块
  （`Z_FIXED` 保证不出现动态块，`check_previews.py` 会在主机上再验一次）。
  换压缩参数就要同步改解码器与校验脚本。
- **解码目标地址**：解出来的 ARGB 放在 `0x00363000`（Kit 精灵图集 `0x00300000..0x00362B00`
  与地面图集 `0x003A0000..0x003E0000` 之间的空档，长度 230 400 B），必须在
  `0x00100000..0x004FFFFF` 的 DMA 窗口内，面板才能用一条 COPY 画出来。
- **抓帧必须先握手**：`capture_previews.py` 内部先发 `%` 等 `GC hold` 再调
  `scripts/capture_frame_jtag.py`，抓完发一个空格放行。绕过这一步会把引擎卡死（见上）。

## 硬件与内存

| 项目 | 结论 |
| :--- | :--- |
| RTL | 继续使用 `main`：仿射引擎（op=4）、数学加速器（VEC1）、16 级命令队列 + DDR 描述符环；本轮把 DMA 目的窗口放宽到 `0x00100000..0x00800000`（地牢地图窗口需要） |
| 图像窗口 | `COPY`/`BLEND` 源与目标都在 `0x00100000..0x00800000`；仿射源额外可读 `0x00800000..0x00CFFFFF` |
| 量子爆破 | 关卡图索引面 639 KiB 在 `.gcram`；576 列 ARGB 环在 `0x00400000`（FB2，游戏期间不显示）；精灵/字体图集在 `0x001E1000` 与 `0x004E1000` 两段 124 KiB 空档 |
| 预览图 | 索引面压缩存 `firmware/locale/gc_previews.c`（四张 23 505 B），运行时解压到 `0x00363000` 成 ARGB（320×180×4 = 230 400 B） |
| 游戏状态 | 新增 `.gcram` 段，基址 `0x02000000`，落地地址由 `scripts/ddr_hi_probe.py` 实测确认 |
| 旧 tile 录制缓冲 | 311 KiB 从 5 MiB 窗口搬到 `.gcram`，避免图集把仿射可读窗口挤爆 |
| OCR 热点 | 64 KiB 不变，新代码全部落在 DDR，`__bss_end` 仍在 `0xf900d000` 以下 |

## 编译 / 上板 / 烧录

```powershell
# 只编 C（5 秒左右，不综合）
python scripts/build_firmware.py

# 编译并 JTAG 下载到 DDR 运行，看串口输出
python scripts/dev.py --boot --observe 10

# 抓一帧存成 BMP（自动跑大厅的 DMA/CPU 参考像素审计）
python scripts/dev.py --attach --observe 6 --grab --out logs/frames/hub.bmp

# 固化到 Flash，实现断电开机即进游戏中心
python scripts/flash_image.py firmware/build/app.flash.bin
```

大厅每次被主机 `P` 抓帧时会重渲染一遍 CPU 参考图并逐像素比对，串口打印
`HUBAUDIT total=00000000`；不为 0 说明 DMA 路径与软件参考不一致，`dev.py --grab` 会直接报错。
（`P` 是固件自己的 UART 抓帧；`capture_frame_jtag.py` 走的是 JTAG dump，两条路都保留。）

## 目录

```text
game_center/
├── firmware/
│   ├── gc_common.h/.c     # 统一输入、60Hz 节流、硬件向量、抓帧、加载画面
│   ├── hub.c              # 开机大厅：列表 + 预览 + 中文标题 + 像素自检
│   ├── game_shmup_branch.c # 雷霆战机（支线 shmup.c 的游戏逻辑，只换底层传输）
│   ├── game_ecs_branch.c   # 地牢幸存者（支线 ecs.c 的移植）
│   ├── qb/                # 量子爆破：支线 qb/src、qb/inc 原文件 + genesis.h/qb_hal.c/qb_entry.c
│   │   └── gen/           #   由 game_center/scripts/qb_assets.py 生成的精灵表与地图尺寸
│   ├── sh_sprites.h       # 图集精灵表（由 scripts/make_shmup_assets.py 生成）
│   └── src_ports/         # 三条支线的原始源码副本，仅作移植对照
├── locale/zh_gc.json      # 本系统的中文翻译表（合并进 firmware/locale/zh_CN.json）
├── assets/                # 图集二进制与原始美术
├── scripts/               # 图集生成脚本
└── docs/hardware_evaluation.md
```

`scripts/` 里的三个大厅相关脚本：`capture_previews.py`（板上实拍五款游戏）、
`make_previews.py`（生成 `firmware/locale/gc_previews.c/.h`）、
`check_previews.py`（主机端解压校验，不需要板子）。

## 验证记录（2026-09-19 深夜，三款支线游戏换原版之后）

- 新 bit（DMA 窗口 8 MiB）+ 新固件 `4 678 988 B`：启动自检 `ST` 全 0、
  `queue=1 ring=1 affine=1 triple_buffer=1`，大厅 `GC hub idle` 每 2 s 心跳。
- 四款游戏逐一从大厅启动并回到大厅（串口 `GC play …` / `GC exit …` / `GC hub`）：
  量子爆破（LOGO→标题→游戏，`qb_ring` 从 480 列补到 1664 列，`underflow=0 axi=0`）、
  雷霆战机、地牢幸存者（`GC play ecs` 本轮补上进门横幅）、Kit（60 FPS，`Q` 由主菜单返回）。
- 预览四张**重拍**并用新图集重建：`make_previews.py` 压缩 31 856 B、
  `check_previews.py` 四张逐字节解压校验通过；大厅抓帧 `logs/frames/gc_hub_v5.bmp`、
  `gc_hub_ecs.bmp` 显示的是各游戏真实画面（不再是同一张 Kit 图或手绘色块）。
- 主机回归 `python3 scripts/test_kit.py`（WSL，ASan/UBSan）全 PASS；RTL 回归 18 项全 PASS
  （含按新窗口边界更新的 `tb_affine_bridge`）。
- 雷霆战机实测：进场图集 89 964 B、背景每帧从 FB2 恢复；`Q` 回大厅不再 `FAIL=5`。

未验证：物理断电冷启动（当前 Flash 里仍是旧 bit/旧应用，需要重新固化才开机即进游戏中心；
见下面"上板状态"）、长时间连续游玩、声音（本项目未接音频）。

## 上板状态（本轮结束时）

- FPGA 通过 JTAG 加载了**新 bit**（`outflow/riscv_hdmi.bit`，含 8 MiB DMA 窗口），
  DDR 里是**新固件**（`firmware/build/blit.bin`，4 678 988 B），串口 COM22 已释放。
- **Flash 未写**：断电后仍会启动旧 bit/旧应用。要让"开机即进游戏中心"生效，需要
  `python scripts/flash_image.py firmware/build/app.flash.bin`（应用区）并在改过 RTL 时
  同步更新配置区（`--configuration`）——这两步会写 Flash，等确认后再做。
# 2026-09-20 适配修复

此前启动/退出测试没有覆盖长按输入与真实渲染错误。本轮已修复三款支线和 main 的
跨帧输入、持续攻击、重入状态、地图布局/边界、精灵裁剪、三缓冲残影、升级菜单和重开。
四款游戏实际持续操作与二次进入板测通过，具体证据和未测边界见
[接入修复记录](docs/adaptation-fixes-20260920.md)，以下旧记录作为历史保留。

使用原 `Play.bat`，重新打开控制窗口即可加载新脚本；F/空格/J 持续主键，K/X 副键，
1–5 大厅启动。构建自动生成缺失/过期资源。应用/配置 Flash 未更新。
