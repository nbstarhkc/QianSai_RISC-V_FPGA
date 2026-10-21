# M1：元素场景热绘制定点化

日期：2026-10-21/22
结论：**热绘制路径已去浮点**，元素场景每颗弹的取整、缩放与倒数不再走 FPU；
宿主 A/B 通过，固件已构建并烧写回读一致。板端帧率/画面验证因 flash 后 UART
输入无响应而待人工重插 USB。

## 1. 改动

在 `stream/scripts/gen_foe_soa.py` 生成器中加入：

- `sp_scale_fix(size, type, ci, &sc, &inv)`：与 `sp_make_words` 的
  `sc = size/nominal`、`sc_fix`、`inv_fix` 表达式逐字相同，只在生成时算一次。
- `sp_make_words_fx(wx, wy, sc_fix, inv_fix, ...)`：屏幕映射
  `sxq = 320<<16 + (wx*K_Q32 >> 16)`，`syq` 同理（`K_Q32 = round(38.6274/10000·2^32)
  = 16590342`），取整规则保持“远离零”。
- 元素表 `Elem` 去掉 `float size`，改存 `int32_t sc_fix, inv_fix`；`elem_add`
  出生时算一次；`elem_draw` 只调用 `sp_make_words_fx`，不再有 float/除法。

`Elem` 结构 28→32 B；`ELEM_MAX` 4096→2048（当前场景 950/1100、标定 2000，
4096 是上一轮遗留），节省 64 KB DDR。

## 2. 宿主 A/B

脚本：`scripts/perf/check_sp_fix.py`（numpy float32 复刻 C 浮点路径）：

```
grid-x:   samples=793455 diff!=0=0
grid-y:   samples=793455 diff!=0=0
random-x: samples=2000000 diff!=0=26 (0.0013%) max|d|=1
random-y: samples=2000000 diff!=0=16 (0.0008%) max|d|=1
edges:    0
element scale 0.10..0.80: all valid (sc 0.278..2.222)
PASS
```

即：网格与边界逐点一致；随机 400 万点只有 42 个 ±1 像素，全部出现在
正好跨半整数舍入边界的点；无任何 >1 的差。

## 3. 构建与烧写

- 构建：`stream/scripts/build_firmware_soa.py --init`（exit 0）；
- M1 产物：`firmware/build/app.flash.bin`，4,963,956 B，
  sha256 `8f06f81098fa34006d386c4e502c535c3b16a4f3c4d8e3108835cec40b02fd6f`；
- 烧写：`scripts/flash_image.py --image ...` → “readback identical”，
  日志 `logs/flash_20261021_235947`；
- 烧写后板子重启到游戏大厅（UART 打印 `GC hub idle`）。

## 4. 板端状态（待用户）

- **UART 输入在 flash 后无响应**：COM11/COM12 发送 `q`/`5` 均无效，
  UART 输出仍为游戏遥测；flash 结束时的 JTAG 编程可能让 FTDI 的 VCP
  TX 侧失效。需要**重插 USB**（或冷启动）后再测。
- 元素场景 16×16/950、14×14/1100 的墙钟帧率与逐像素 A/B 因此尚未取得；
  基线数据见 `docs/perf-element-20261021.md`（950/1100 已贴 59 fps）。
- 冷启动功能按纪律留给用户验证。

## 5. 下一步

M2：普通关卡 `sp_make_words_c` 已接入（64 槽 sc/inv 缓存，见 STATE）；
下一片是 `d2_shape`/`emit_cell` 与 `rr_fastmath.h` 的 double 开方/除法。
