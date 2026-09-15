# deliver_bootcenter/ —— 应用中心（GAME CENTER）上板产物

开机自启的选游戏菜单。这一版**在板上验证过的**部分：
菜单能起来、能被串口/板载键操作、"PLAY rROOTAGE"能把游戏 app 从 Flash 装进 DDR 0x1000
并跑起来（游戏正常进标题、进关、60 帧校准）。**未验证**：换镜像（CBSEL/CONFIG 重配置），
见下面"待你验证的一步"。

| 文件 | 大小 | 用途 | 烧到 Flash 的地址 |
|---|---|---|---|
| `merged.hex` | 5,111,808 B | **合并镜像**（官方 selectable_flash_image / internal）。image0=应用中心位流，image1=第二个镜像 | `0x000000`（第 4 个参数传 `1703936`）|
| `menu_flash.bin` | 8,144 B | 菜单 app（`QBAP` 头 + dest=0xC0000）| `0x380000` |
| `game_flash.bin` | 515,588 B | rrootage 游戏 app（`QBAP` 头 + dest=0x1000）| `0x390000` |
| `appcenter.bit` | 2,538,960 B | 应用中心位流（= merged.hex 的 image0），JTAG 临时用 | JTAG |
| `imageA.hex` / `imageB.hex` | 2.5 MB | 两个镜像的 Efinity hex（改合并镜像时用）| — |
| `menu.bin` | 8,128 B | 菜单 app 裸镜像（无头）| — |

## 身份

```
merged.hex        sha256 e99e61948a1b454c24ee586d752649fe69edf2cc03796532bd1be4f7304be8ea
appcenter.bit     sha256 2d6f99ae997623b26da8eb35250d4673d4c3ddd76d726743ad9d099c561740b8
menu_flash.bin    sha256 033b63638f92995ecc96eae0c6116a7ffa7c0920ab4bc9622a90bf386acd7ab1
game_flash.bin    sha256 a5e828fdc9bd343c2ec963bb3f82f6ff6cef431293ae5103cf7782ed88622795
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
