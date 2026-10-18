# 云端提交审查：3a3364a 与 c078729（2026-10-18）

**审查基准**：远端 `origin/main` = `c078729`（2026-10-16），上一提交 `3a3364a`（2026-10-14）。
本地检出为 `9bdbc0f`（2026-10-13），不含这两个提交；**本文所有行号只对 `c078729` 有效**。
本机 `git fetch` 被连接重置，提交内容通过
`gh api repos/nbstarhkc/QianSai_RISC-V_FPGA/commits/<sha>` 读取。
**本文只记录审查结论，不修改任何源码。**

## 一、两个提交改了什么

### 3a3364a `fix(stream): 弹幕不转/隐形/形式不对 修复 + 性能瓶颈实测`

- **RTL 关键修复**：`stream/rtl/sprite_batch.v:111` 的 `d2_trig_rom u_trig` 原来写在
  `q_ang` 等 `q_*` 声明之前，Verilog 把 `q_ang` 建成 1 位隐式网，片上三角表地址恒 0
  （弹幕永不旋转）；Verific 在 map 日志报 `VERI-2561`，仿真把两条网合并所以只在板上错。
- **资源**：`stream/rtl/d2_trig_rom.v` 表宽 32→18 位（值域内逐位等价），省约 90 XLR；
  提交称 PnR 由 `60060/60059` 装不下变为通过。
- **SoA 语义**：`hot_to_foe` 只回写运动/状态，不回写外观；步进循环改回槽位正序；
  绘制分字段取数（运动/帧数取 `h[]`，外观/存活取权威池 `foes[]`）；BATTERY 判据读池；
  角度每帧现算 `1023-get_deg(x-px,y-py)`。
- **绘制契约**：`sp_draw_bullet` 改为返回“已处理/超契约”，超契约回退 `d2_shape`；
  op9 的 `raw` 位必须为 0（`raw=1` 会强制 `sc=1.0`、tint 取错、alpha=0 → 隐形）。
- **构建**：SoA 树加 `-DRR_SOA=1`；新增 `stream/docs/stream-bringup-20261013.md`。
- 提交声称的板上数字（本次未复测）：1010 弹满相稳态 48.8 fps（原固件 18.2），621 弹
  57.5 fps，0~100 弹 59 fps；op9 相对 CPU 环 2.0×；弹幕绘制 6.3 ms vs 19.8 ms；
  演示模式（关降速）满屏 1010 弹约 11 fps。验证为 256/284 逻辑步逐弹元组指纹一致、
  逐像素 A/B 0 差、五游戏回归 PASS。

### c078729 `feat(gamepad): RT 开火 + 体感设置页(分轴) + 体感接入 rRootage + 手柄震动`

- **输入**：开火改 RT（`rt>=24`），GC_A 保留；输入快照 7 字压到 4 字；修 `ry` 读错。
- **体感设置页**：大厅 Y 打开，每轴死区/灵敏度/指数/反向；A 切 X↔Y 列，←→ 调值
  （两端回绕），B/Y 关闭即存；页面接管整帧绘制。
- **体感进 rRootage**：`GcInput.mx/my → RrInput → mot_step` 折成 ±1 步进喂
  `player_set_input`，右摇杆保持 16 位。
- **震动**：新增 host→device 通路（`usb_gamepad_outbox` + 轮询间隙 OUT 包 + EP5 +
  NAK 重试 + `out_ok`）；BOSS 掉血 40~48 持续震，停止包连发 24 帧；大厅 `v` 自检、
  `n` 急停。
- **持久化**：体感参数复用 kit 存档记录尾部 32..45 字节（magic/版本/CRC 不变），
  `kit_save_init()` 保证大厅先加载存档再写。
- **工具**：`flash_image.py` 加 `--timeout`（原 180 s 硬超时会在写 4.9 MB 中途打断）
  与 `--readback-only`。
- 提交声称：位流 `0xd7d6dd45`、应用回读一致、接收器枚举/轮询正常、一次 `v` 触发
  `rmb` 0→32。

## 二、高优先级确认缺陷

### H1. 左摇杆只剩半量程，所有模拟操控游戏速度减半

- **证据**：`rtl/usb_gamepad_host.v:66-69` 把 0x88 压成 `{ly[15:8], lx[15:8], ry}`；
  `firmware/usb_gamepad.h:39-40` 的 `USB_GAMEPAD_LX8/LY8` 取 16 位轴的**最高字节**
  （Q7，满量程 ±128）；`game_center/firmware/gc_common.c:219-222` 直接把它当 Q8 赋给
  `out.ax/ay`。旧代码是 `lx*256/32767`，满量程 ±256。
- **影响**：所有按 `ax*K/256` 缩放的消费者只剩一半速度：
  Kit `firmware/kit/runtime.c:620`（`KQ=256`）、雷霆
  `game_center/firmware/game_shmup_branch.c:323`（`sh_ax*7/256`）、地牢
  `game_center/firmware/game_ecs_branch.c:868`（`in_ax*53/256`）、量子
  `game_center/firmware/qb/src/actors/player.c:83`（`velocity*ax/256`）。
  斜推模长也从 256 降到约 180。死区 24（×256=6144）物理上是对的，所以
  “能动、死区正常”的快速测试不会暴露，只有手感和速度减半。
- **建议**：`out.ax=(int16_t)(lx*2)`、`out.ay=(int16_t)(-ly*2)`（必要时 ±256 钳位）；
  `GC_STICK_DEADZONE8=24` 不动。
- **状态**：代码级确认；本次未上板复测。

### H2. SoA 密集活跃表在 `foe_init()` 不复位，高弹数时新弹可能不绘制

- **证据**：`stream/firmware/foe_sim_soa.c:339-344` 定义 static
  `foe_live_idx[]/foe_n_live`；`foe_init()` 只清 `spc/foe_live_flag/g_cmd_used`
  （:399-406），**没有 `foe_n_live=0`**。`rr_begin_stage()` 与 `rr_title_demo()`
  都会在会话中途调用 `foe_init()`
  （`game_center/firmware/rrootage/frame_sim.c:615,629`）。
- **机理**：旧索引留在表里但 flag=0；新槽位 spawn 时 `foe_mark()` 以
  `_now && !_was` 判定，会再次 push。`foe_live_push` 不查重，且到 `FOE_MAX`
  后静默丢弃（:340）。步进循环已改为按槽位正序 + flag（3a3364a），所以旧索引
  不再导致重复移动；但绘制循环仍只遍历密集表（`foe_sim_soa.c:1033`），
  表被历史/重复条目占满后，新弹**会移动、会碰撞，但不画**。
- **触发**：标题演示→开游戏、演示换关、每关开始。高弹数场景（风暴/后期）叠加
  历史条目后更容易提前饱和。
- **建议**：`foe_init()` 加 `foe_n_live=0;`（并清 `foe_live_idx`）；
  `foe_live_push` 加去重或断言。
- **状态**：代码级确认；本次未上板复现。

### H3. 震动 OUT 传输错误后 `out_busy` 永久卡死

- **证据**：`rtl/usb_gamepad_auto.v:193` 启动 OUT 包时置 `out_busy<=1`，只在
  `O_DONE` 清（:199）。`packet()` 的任意 `reg_access` 在 `IO_WAIT` 遇到 `io_error`
  会直接进 `RECOVER`（`IO_WAIT: state<=io_error ? RECOVER : io_return`），
  而 `RECOVER`（:211）与 `BOOT` 都不清 `out_busy`。
- **影响**：之后 `POLL_DONE` 的 `if(out_pending && !out_busy)` 永远为假；
  outbox 的 `pending` 也等不到 `out_ack` 翻转。一次 OUT 错误后，本次上电内震动
  永久失效。`gc_rumble_fail()` 还是恒返回 0 的桩（`gc_common.c:89`），
  UART 上只能看到 `out_ok` 不再增长。
- **建议**：`RECOVER` 里加 `out_busy<=0; out_tries<=0;`（或放进 `BOOT`）；
  把 `out_fail` 接进 APB 快照，让 `gc_rumble_fail()` 返回真实值。
- **状态**：代码级确认；未构造总线错误做板上复现。

## 三、中优先级

1. **mailbox 仍是 224 位**：`rtl/usb_gamepad_snapshot.v:5,7` 没跟 4 字压缩改，
   host 用 128 位接 224 位端口（高 96 位零扩展/截断），功能对但白占约 192~448 个 FF。
   本次提交的理由正是逻辑单元 100% 占用，建议改成 `[127:0]`。
2. **`reports/errors` 收窄到 8 位**：`rtl/usb_gamepad_auto.v:11`。2 ms 轮询约
   500 报/秒，8 位约 0.5 s 回绕；`scripts/test_gamepad_board.py:46` 的
   `last > first` 断言在约 7 s 采样窗内会随机受回绕影响，可能假失败。UART 的
   `pad=` 也不再单调。建议至少保 16 位，或测试改成模 256 差值。
3. **断链后缓存输入不清**：`gc_gamepad()` 在 `!present` / `!VALID` 时直接返回
   （`gc_common.c:194,200`），不清 `gc_pad_ax/ay/rx/ry/mot_x/mot_y`；大厅实时读数
   与体感页 OUT 表会冻结在最后一次值（游戏内安全，因为局部 `out` 零初始化）。
4. **震动接口名不副实**：`USB_GAMEPAD_RUMBLE_LEVEL(right,left)` 是 16 位
   （`firmware/usb_gamepad.h:31`），但 outbox 只接 `level_p[7:0]`
   （`rtl/usb_gamepad_outbox.v:10`），payload 又把同一个值同时写进左右马达
   （`rtl/usb_gamepad_auto.v:50`）。当前调用都传相同值所以无害，但“左右独立”是假的。
5. **outbox 默认命令与注释不符**：`cmd_q<=13'h0692`（`usb_gamepad_outbox.v:24`）
   解出来是 pid=0x92、ep=6，注释却写“PID OUT on endpoint 2”；firmware 总是先写 b4，
   只影响“忘了写命令”的调试场景。
6. **震动只在 `present()` 后判断链路**：`gc_rumble()` 只查 `usb_gamepad_present()`
   （读 ID 寄存器，控制器活着就为真），不查 `VALID`。接收器拔掉时请求会留在
   outbox 里，重新插上后可能补发一次旧强度。建议加 `state&VALID` 判断。
7. **rRootage 抓帧缺 `sync_cache()`**：`game_center/firmware/rrootage/rr_port.c:575`
   的 `present_wait(); gc_capture(V(0x10));` 没有在 CPU 读帧缓冲前清 D-cache，
   与项目自己的缓存契约（`firmware/main.c:101-125` 自检）及其它游戏不一致。
8. **诊断键冲突**：`'j'` 既被 `gc_poll()` 映射成 GC_A，又被 `rr_diag_key()` 当关卡
   阶梯（`rr_port.c:148`）；`'t'` 既回标题又切 `dual_sample`（:151）。改 RT 开火后
   更容易误触。

## 四、低优先级 / SoA 语义

1. **普通弹的池坐标长期不更新**：`hot_to_foe` 只对 BML 活弹和近船碰撞调用，
   `BULLET` 的 `foes[].x/y/mx/my` 停在出生值。BOSS 死亡时
   `clearFoesWithFrag()`（`game_center/firmware/rrootage/boss_sim.c:703-710`）
   会读这些字段生成碎片起点/方向，碎片可能用旧坐标；`foe_pipe_flush` 若重开也是坏的。
2. **`foe_live_drop` 是 O(n)**：`stream/firmware/foe_sim_soa.c:343` 每次击杀线性扫
   密集表，千弹风暴里大量击杀会退化成 O(n²)。可用 `slot→list_index` 反查表。
3. **绘制仍反序**：步进已改正序，但 `foe_draw_bullets` 仍从 `foe_n_live-1` 往下画
   （`foe_sim_soa.c:1033`）。rRootage 弹幕多用 max 混合，大概率看不出，但与
   原版顺序不一致，且和 3a3364a 的“步进正序”不对称。
4. **`hub.c` 两处 dead code**：`hub_body`/`hub_body_text` 末尾的
   `if(hub_motion) motion_panel_*` 在早退之后永远不执行（`game_center/firmware/hub.c:410,499`）。
5. **空的 `#ifdef RR_MM_DIAG #endif`**：`game_center/firmware/rrootage/draw2_sim.c:1156`
   与 `stream/firmware/draw2_sim_soa.c:1172` 各留一个空块，只有注释、无代码。
6. **体感满量程是 255 不是 256**：`gc_motion_shape()` 最后 `v>>=7`，32767>>7=255，
   再被 `if(v>256)` 放过。0.4% 的量化差，可忽略；若要严格对齐 Q8 可改为四舍五入。

## 五、构建与验证风险

1. **云端 HEAD 提交了别人的绝对路径**：`stream/scripts/_bf_soa_impl.py:15,133`
   是 `C:/Users/Eren_change/...`。`build_firmware_soa.py` 每次会重新生成该文件
   （用当前仓库根），正常构建会自愈；但直接运行/复制这个文件会编译错仓库。
   建议改相对路径或不提交生成物。
2. **SoA 构建不是事务性的**：`build_firmware_soa.py` 原地改主树 `firmware/hw.c`、
   `render.c`、`game.c`、`main.c`；中途某个 anchor 找不到时，前面的 patch 已落盘。
3. **综合会覆盖 SoA 固件**：`stream/scripts/build_fpga_w2.cmd:12` 内部跑 stock
   `scripts/build_firmware.py --init`，把 `firmware/build/blit.bin` 换成 stock 镜像；
   综合后必须重跑 `build_firmware_soa.py`。`stream/scripts/full_chain.cmd` 只调
   `build_fpga_w2.cmd` 然后 `scripts/dev.py --no-build --boot`（:16,:25），
   **没有重跑 SoA 构建**，所以它标的 “boot SOA firmware” 可能实际启动 stock 固件；
   各步也没有退出码检查。
4. **`$readmemh` 用相对路径**：`stream/rtl/d2_trig_rom.v:12-13` 是
   `stream/rtl/*.hex`，必须从仓库根跑 Efinity；否则三角表全 0，症状与刚修的
   `q_ang` 隐式网相同（弹幕不转）。
5. **测试门偏弱**：`scripts/test_rrootage.py:8,21-32` 编的是 stock
   `game_center/firmware/rrootage/*.c`，不是 `stream/firmware/*_soa.c`；
   `tests/test_rrootage.c` 打印的 `desc_hash` 没有任何脚本断言；
   `stream/scripts/build_host.py` 测的是 `stream/src` 原型，不是板端生成物。
   SoA 路径目前唯一真正的门是板上 A/B 和五游戏回归。
6. **工作树里的 `firmware/build/` 是 SoA 镜像**（`blit.map` 有 `FoeHot`、
   `sp_draw_cell`），stock 构建脚本不会产生它；直接拿这个 `.bin` 去烧/测，
   跑的代码和 checked-in 源不一致。
7. **资源余量**：最新 w2 综合约 60.6K/60.8K XLR（99.7%）、252/256 M9K；
   `sprite_batch` 约 9.5K XLR（15.6%）。后续任何 RTL 功能都要先腾逻辑，
   224 位 mailbox 的冗余 FF 不是小数。
8. **生成器里的无检查替换**：`gen_draw2_soa.py:23-34` 的全局
   `(int64_t)→(int32_t)` 替换没有出现次数检查；`gen_top_w2.py` 后半段也有几处
   无 guard 的 `str.replace()`，上游文本一变可能静默丢 APB 解码。

## 六、验证状态与边界

- 本次只做代码与提交内容审查：读取了两个提交的完整 patch 及 `c078729` 的
  `gc_common.c/h`、`hub.c`、`save.c/h`、`usb_gamepad.h`、四个 USB RTL 文件、
  `foe_sim_soa.c`、`draw2_sim_soa.c`、`rr_port.c`、`rr_loop.inc`、
  `_bf_soa_impl.py`。**没有综合、没有上板、没有跑主机测试。**
- 三个高优先级问题都是代码级确认（类型/位宽/控制流可直接推出），但未在板上
  复现；H2 的实际触发概率取决于每关存活弹数与演示路径，建议用“标题演示→开游戏→
  连打数关”加风暴场景验证。
- 提交里声称的帧率、逐像素 A/B、元组指纹等数字属于云端作者的板上实测，
  本次未复测，引用时应保留“提交声称”限定。
- 本文不修改源码；原始 patch 因 `logs/` 被 `.gitignore` 忽略，未入库，
  可用 `gh api repos/nbstarhkc/QianSai_RISC-V_FPGA/commits/<sha>` 复取。
