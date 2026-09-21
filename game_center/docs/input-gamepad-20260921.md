# 手柄按键补全、板载按键移除与操作说明

用户反馈：手柄能操作部分游戏，但有些游戏没有手柄按键（例如想退出却按什么都没用），
而且界面上只写键盘按键（"按 F 开始"），没有说明手柄对应哪个键；板载 KEY0-3 已经过时，
只保留电脑键盘和手柄。

## 输入映射（本轮定稿）

| 功能 | 键盘 / Play.bat | 手柄 |
| --- | --- | --- |
| 移动 / 菜单选择 | WASD、方向键 | 左摇杆、十字键 |
| 主键：确认、开火、开始 | F、空格、J、回车 | **A** |
| 副键：技能、暂停、切模式 | K、X | **B 或 X** |
| 返回 / 暂停（原 Q） | Q、ESC | **START 或 BACK** |

实现要点：

- 固件新增 `GcPad gc_gamepad(void)`（`game_center/firmware/gc_common.[ch]`），每渲染帧
  只读一次快照，把 `0x80`（方向/A）和 `0x8C`（原始 Xbox 兼容位图）合成与键盘同一套
  `pad/rise/back` 语义：A 用硬件上升沿计数器（短按不丢），B/X 用位图边沿，
  START/BACK 只产生一次 `back` 边沿（按住不会连发）。
- `gc_poll()` 不再读 `SYSTEM_GPIO_0_IO_CTRL`：板载 KEY0-3 从输入路径里彻底移除，
  只剩电脑键盘/Play.bat 控制器和手柄。Kit 的独立输入路径（`firmware/game.c`）
  同步改造：手柄方向并入按住掩码、A 走 `kit_input('f')`、START/BACK 走 `kit_input('q')`，
  板载按键与 `board_mask`、`input_prev_buttons` 一并删除。
- 断链/重新枚举时丢弃锁存值，重连不会产生"幻影确认"；手柄不在线时完全不影响键盘。

## 界面说明（每个游戏都写清手柄键位）

| 位置 | 文本 |
| --- | --- |
| 大厅底部 | `A D/摇杆 选择  F/A 开始  1-5 快速  Q/START 返回` |
| 大厅手柄图例 | `手柄: 摇杆 移动  A 主键  B 副键  START 返回` |
| 大厅每款游戏 | 例如 `WASD 移动  F/A 确认  Q/START 暂停`、`WASD 移动  F/A 开火  K/B 模式  Q/START 返回` |
| Kit 主菜单/暂停 | `WASD/摇杆 选择   F/A 确认   Q/START 返回`；宝箱 `F/A 领取全部奖励`；结算 `F/A 返回主菜单` |
| 雷霆战机 | `Q/START 返回`、`按 F 或 PAD-A 重开` |
| 地牢幸存者 | `移动: WASD/摇杆`、`确认: SPACE/PAD-A`、`Q OR START 退出`、中文 `按A开始/按A重开` |
| 量子爆破 | 标题 `PRESS F OR PAD-A`（原 `PRESS START BUTTON`） |
| rRootage | 标题 `WASD/STICK-SELECT  F/A-START  K/B-MODE  Q/START-EXIT` |

中文来自 `game_center/locale/zh_gc.json` 与 `firmware/locale/zh_CN.json`；新增
摇/杆/手/柄/副/键 六个字，已重跑 `scripts/build_font.py`（293 字）。

## 验证

- 主机 ASan/UBSan：`scripts/test_game_center.py` 新增手柄用例——A 计数器一次性确认、
  B/X 副键、START/BACK 只触发一次 `back`、断链清位、重连不产生幻影按键，
  并断言板载 GPIO 不再影响 `pad`；`scripts/test_kit.py` 新增 Kit 手柄用例
  （A 确认进关、START 暂停、摇杆持续移动、方向/A 不会误暂停）。两者全 PASS。
- 板测：`logs/gc_controls_pad_buttons.json` 五款键盘回归全 PASS，欠载/AXI 全零。
- 实际抓图（RGB888）：`logs/frames/pad_buttons/hub.bmp`（大厅三行说明与手柄图例）、
  `kit_menu.bmp`（`WASD/摇杆 选择  F/A 确认  Q/START 返回`）、
  `rr_title.bmp`（`WASD/STICK-SELECT F/A-START K/B-MODE Q/START-EXIT`）。

## 手柄总线状态（需要现场确认）

本轮 JTAG 重载前，USB 主机累计到 **501 541 条有效报告 / 18 次错误**，说明接收器
之前确实在线并被轮询（与用户"能操作"一致）。随后计数不再增长，`pst=00001000`
（状态机 16=DELAY，反复回到 ATTACH 重试），D+/D- 上看不到设备上拉。
重新配置 FPGA（USB 主机完全复位）后仍是 0 报告、同样状态，因此**不是主机卡死**：
总线上没有设备。请检查接收器供电/黄灯与 J28 四根线（5 V、GND、D+、D-）后复测；
插回后 `pad=` 计数应持续增长、错误数保持 0。

## 追加修复（同日）：Kit 方向掩码累积导致"移动不了"

用户反馈"手柄启动了但移动不了"。实测接收器已在线（报告数持续增长、错误 0、
状态机 POLL、valid=1），问题在 Kit 的输入合并上：

Kit 有自己的一套输入路径，方向来自 `mask` 这个**跨帧保持**的按住掩码
（PC 控制器每 100 ms 用 `*`+字节包刷新它）。本轮最初把柄方向写成
`mask |= gp.pad&15`，于是每按过一个方向就把该位永久留在掩码里：

- 先按右再按左 → 掩码同时有左右两位 → `dx=(右?1:0)-(左?1:0)=0`，**完全走不动**；
- 四个方向都碰过之后掩码=15，角色彻底钉住；
- 松手后也会继续朝最后方向走。

修复：把 PC 包的方向位单独存 `pad_mask`，每帧重建
`mask = pad_mask | (gamepad directions)`，不再累积。板测
`logs/kit_move_check.uart.log`：按住右 x=1683→2259，松手后 x 恒为 2383
（旧版会继续走或互相抵消）。

同时新增两个诊断面：

- 大厅标题右侧常驻 `PAD LIVE/NO LINK` + `L R U D A` 指示灯，直接显示 FPGA
  当前收到的方向/主键位（抓图 `logs/frames/pad_buttons/hub_pad.bmp`）。
- Kit 的周期报告新增 `pad=`（报告数）、`pad_err=`、`pad_st=`（0x80 原始快照），
  出问题时串口日志即可判断是"手柄没到位"还是"固件没吃进去"。

主机回归同步加了"松手必须清零"的断言（`tests/test_game_input.c`），
五款板测回归 `logs/gc_controls_pad_fix.json` 全 PASS。

### 接收器是"断续在线"（硬件侧，需现场处理）

修好掩码后继续观察总线，发现链路会周期性掉线再重枚举：

| 时刻 | 报告数 | 错误 | 状态机 | valid |
| --- | ---: | ---: | --- | --- |
| 首次观察 | 188 048 | 0 | 13 POLL | 1 |
| 45 秒后 | 261 048 | 0 | 13 POLL | 1 |
| 约 11 分钟后 | 523 674 | 18 | 16 DELAY | 0 |
| 之后 45 秒采样 | 523 674（不变） | 18 | 16 DELAY | 0 |

即：接收器能稳定工作数分钟（50 万条报告、0 错误），随后从总线上消失，
主机进入 ATTACH/DELAY 重试，此时**任何手柄输入都不会到游戏**（固件会按设计
清空按键与方向，角色自然不动）。这不是固件或主机卡死（重新配置 FPGA 后同样），
需要检查接收器供电是否在无线收发瞬间跌落（例如整板只由 JTAG 5 V 供电）、
以及 J28 四根线的接触。大厅标题右侧的 `PAD LIVE/NO LINK` 指示灯可以直接看到
当前状态：显示 `NO LINK` 就是链路掉了。

## 追加修复（同日）：手柄 START 在 Kit 主菜单里退不回大厅

用户反馈"怎么返回游戏大厅，按了都没用"。根因：Kit 把显示交还大厅这件事**只挂在
Q 键的字符处理上**（`ch=='q' && kg.scene==K_MAIN -> kit_return_hub=1`），
而 `kit_input('q')` 在 K_MAIN 里只是把 scene 再设成 K_MAIN（空操作）。
手柄的 START/BACK 走的是 `kit_input('q')`，所以在 Kit 主菜单里按 START 永远没反应；
其余四款（雷霆/量子/地牢/rRootage）用的是 `in.back`，一直是好的。

修复：手柄 back 边沿在 `kg.scene==K_MAIN` 时直接置 `kit_return_hub`，
其余场景仍按 Q 语义（暂停/返回上一层）。主机用例覆盖了
`K_MAIN + back -> kit_return_hub`、暂停 START 恢复、以及
暂停→选第二项 A→退出确认→选第二项 A→主菜单→START 的完整链路。

板测 `logs/kit_exit_check.uart.log`：场景 4(run) → 7(pause) → 10(quit) →
0(main) → `GC hub`，全程用同一套 kit_input/kit_return_hub 路径。
暂停菜单现在多印一行指路：`回大厅: 选第二项 按A 两次 再按 START`
（抓图 `logs/frames/pad_buttons/kit_pause.bmp`）。

大厅手柄指示灯同时扩成两排：`L R U D A` + `B X S T`
（S=START、T=BACK），可以直接确认这两个键是否被接收器上报。

## 追加：摇杆改为真正的 360 度模拟量（不再是 8 向）

用户要求"摇杆 360 度方向移动，不是固定 8 方向"。原先输入层只把左摇杆折算成
方向位（8 向），本轮增加一路模拟量：

- `GcInput/GcPad` 新增 `ax/ay`：**Q8 屏幕坐标**（x 右为正、y 下为正，
  模长 ≤ 256），来自寄存器 `0x90`（LY:LX），带 6000（≈18%）死区，
  静止不漂移；键盘/十字键仍走原来的方向位。
- **Kit（幸存者）**：新增 `kit_set_analog()`，向量先做圆形限幅（斜推不会更快），
  移动改成 `速度 × 向量`；轻推走得慢、推满走满速、任意角度都行。
  键盘仍是原来的 8 向手感（数字路径完全保留）。
- **地牢幸存者**：`desired = input × Speed{300}` 现在用模拟向量，
  速度插值（`AccelerationSpeed`）不变；键盘/十字键仍 8 向。
- **雷霆战机**：横向速度按摇杆比例（Q8×7/256），键盘仍固定 7 px/帧。
- **量子爆破**：给 Genesis 侧加了 `JOY_readAnalog()`，`processMovement` 里
  摇杆离中时由模拟量接管（否则硬件同时抬高的方向位会让速度翻倍），
  十字键离中为零，仍走原版 Genesis 数字路径。
- **rRootage 保持原版街机 8 向**：它的自机移动表 `shipMv[8]`、激光宽度与
  判定都是按原版数字方向调过的，改成模拟会偏离原作手感；如需要可再单独评估。

主机回归新增：Kit 45° 斜推必须斜向移动且单轴位移小于直推（证明没有 8 向斜向加成）、
四分之一推程必须更慢、回中后向量归零；ECS 同样验证斜向行走。
五款板测回归 `logs/gc_controls_analog.json` 全 PASS。
串口报告新增 `ax=/ay=`（Q8 十六进制），大厅/游戏报告里能直接看到当前摇杆向量。
大厅底部右下角也常驻显示 `X +nnn Y +nnn`（Q8，推杆时实时变化），
抓图 `logs/frames/pad_buttons/hub_axis.bmp`；手柄在线但这两个数不动，
就说明接收器没有上报摇杆轴（而不是固件没吃）。

## 边界

- 手柄的物理摇杆/按键操作需要人工确认；本轮只验证到"寄存器映射 + 输入合并 +
  界面文本"这三层，以及此前 50 万条报告的在线记录。
- LB/RB/Y/摇杆按下等键位本轮未映射（游戏里用不到），需要时再补。
- 未写应用/配置 Flash，未提交/推送。
