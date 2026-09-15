# deliver_bootcenter/ —— 应用中心（GAME CENTER）上板产物

开机自启的选游戏菜单。这一版**在板上验证过的**部分：
菜单能起来、能被串口/板载键操作、"PLAY rROOTAGE"能把游戏 app 从 Flash 装进 DDR 0x1000
并**持续跑起来**（实测连续 tick 11953 ≈190 秒、356 条帧统计、fps 59 / tps 61~63、
`present retry`/引擎错误/缓冲兜底全 0）。**未验证**：换镜像（CBSEL/CONFIG 重配置）。

| 文件 | 大小 | 用途 | 烧到 Flash 的地址 |
|---|---|---|---|
| `merged.hex` | 5,111,808 B | **合并镜像**（官方 selectable_flash_image / internal）。image0=应用中心位流，image1=第二个镜像 | `0x000000`（第 4 个参数传 `1703936`）|
| `menu_flash.bin` | 8,208 B | 菜单 app（`QBAP` 头 + dest=0xC0000）| `0x380000` |
| `game_flash.bin` | 515,956 B | rrootage 游戏 app（`QBAP` 头 + dest=0x1000）| `0x390000` |
| `appcenter.bit` | 2,538,960 B | 应用中心位流（= merged.hex 的 image0），JTAG 临时用 | JTAG |
| `imageA.hex` / `imageB.hex` | 2.5 MB | 两个镜像的 Efinity hex（改合并镜像时用）| — |
| `menu.bin` | 8,128 B | 菜单 app 裸镜像（无头）| — |

## 身份

```
merged.hex        sha256 e99e61948a1b454c24ee586d752649fe69edf2cc03796532bd1be4f7304be8ea
appcenter.bit     sha256 2d6f99ae997623b26da8eb35250d4673d4c3ddd76d726743ad9d099c561740b8
menu_flash.bin    sha256 140c2fa92ca8b0abc60f05d2dadbf3f45f3f38479ceebbad01e38b26eabb87bd
game_flash.bin    sha256 386de7e46bc48b1b0bdb951a5f9dba75639d3f2dedb0f3de82c89fb199e6f413
硬件修订          0xac = 0x26091504（含应用中心寄存器 0xb4）
能力位            0xa4 = 0x1f（bit4 = 应用中心）
```

## 上板：烧 Flash（掉电即应用中心）

在 `board/` 目录：

```bash
python flash_tool.py write 0x0 ../board/deliver_bootcenter/merged.hex 1703936
python flash_tool.py write 0x380000 ../board/deliver_bootcenter/menu_flash.bin
python flash_tool.py write 0x390000 ../board/deliver_bootcenter/game_flash.bin
```

三条都应打印 `FLASH WRITE PASS`。写完按复位（或断电重上电）。

## 上板：JTAG 临时加载（不改 Flash）

```bash
python tools/appcenter_test.py --img board/deliver_bootcenter/appcenter.bit --secs 20 "6:\\r"
```
（第 3 个参数是"第 6 秒发回车"，即选菜单第一项 = PLAY rROOTAGE）
或手动：`python tools/appcenter_test.py --img ... --secs 12` 然后自己按键。

## 操作

- 板载键：**KEY2/KEY4 = 上下选择，KEY3 = 开始**（与游戏标题页一致）
- 串口：`w/s/a/d` 选择、回车/空格 开始（桌面键盘脚本直接可用）
- 菜单里 `p` 抓帧（`SHOTRAW1` 格式，`python tools/grab_frame.py 2 board/tmp/x 0`）
- 回菜单：按板上复位键（器件重新从 Flash `0x0` 启动 = image0）

## 待你验证的一步（换镜像）

菜单里第 2/3 项是 `RECONFIG TO IMAGE 1 / 0`，它们写引擎寄存器 `0xb4` 的
`CBSEL + CONFIG` 让器件从 Flash 自我重配置。**实测：JTAG 配置进来的镜像里写这个
寄存器不触发重配置**（`0xb4 after 00000100` 说明寄存器已置位、但器件没动）。
推测：RU 要求当前镜像本身是"从 Flash 配置进来"的。所以请：

1. 断电重上电（或按复位）让器件从 Flash `0x0` 启动；
2. 串口应看到 `BOOT: hw 26091504 ...` → `BOOT: image app app 0x00380000 ... -> 0x000c0000`
   → `[menu] GAME CENTER ...`，屏幕上应出现金色高亮的菜单；
3. 在菜单里选 `RECONFIG TO IMAGE 1`：应看到**新的启动横幅**（`BOOT: ... 0x00390000`），
   然后游戏起来 —— 那就是换镜像成功；选 `RECONFIG TO IMAGE 0` 应回到菜单。

这一步同时回答工程里长期挂着的问题：**真实断电后 FPGA 是否从 Flash 配置位流**。

## 恢复你原来的镜像

动 Flash 之前整片 8 MiB 已备份（本地、未入库）：
`tmp/bootcenter/flash_full_raw.bin`，sha256 `55caea76b24f7ecefc407953eb4babeeea6092db8dc15e52ecd15daf921f3cb4`，
内容是"交付版 rrootage 位流 `0x0` + 交付版游戏 app `0x380000` + 幸存者图集 `0x400000`"。

```bash
cd board && python flash_tool.py write 0x0 ../tmp/bootcenter/flash_full_raw.bin
```
（8 MiB 整片写回；也可只写 `0x0` 那 843,105 字节 = 交付版位流。）

## 2026-09-15 追加修复：从菜单进游戏后画面冻死

**症状**：在菜单里选 `PLAY rROOTAGE`，游戏起来（串口打出 `CAL: 60 vsync`）后画面冻住，
串口一条帧统计都不出。**原因**（是我这份移植的帧调度 bug，不是游戏逻辑）：

- 扫描器寄存器 `0x04` 的 bit0 是 `enabled` —— **菜单 present 过一次之后就恒为 1**，
  且 `front` 停在菜单最后画的那块（菜单第一帧画的是 FB0）；
- 游戏侧 `g_back_fb` 初值是 0，于是"别写正在扫描的缓冲"那段保护自旋条件
  `enabled && back == front` 永远成立 → **死等**（三块缓冲明明还有空闲的）。

**修复**（`sim/frame_sim.c`，只动帧调度，不动游戏逻辑）：
1. 启动时把 `g_back_fb/g_disp_fb` 从**当前 front** 推出来，并挑一块**不等于 front** 的
   作为这一帧要画的缓冲（三块里总有既非 front 也非 pending 的）；
2. 保护自旋加 5 ms 上限兜底：超时就换到空闲那块并打一行 `fb wait stuck`（本轮实测从未触发）；
3. 菜单 app 在跳转前等 `pending` 落定（≤3 ms），交接更干净。

**验证**：菜单 → `PLAY rROOTAGE` → 连续 tick 11953（≈190 秒）、356 条统计、fps 59、
tps 61~63、`present retry` 0、`engine error` 0、`fb wait stuck` 0。
（`uf` 从 13 涨到 19，即约 190 秒里 6 次单行扫描欠载 —— 比交付版的 0 略差，
可能是交接前后的头几帧，肉眼是偶发一条品红细线。要清零可以再查。）
