# 工程继续优化交接报告 - 2026-09-18

## 工作总结

已接手RISC-V + FPGA HDMI游戏工程，继续排查和优化。本次工作在2026-09-18前置串行化修复的基础上，进行了完整验证和问题诊断。

## 当前版本状态

### 硬件验证
- **FPGA版本**: 0x26091801（APB 0xf810020c读回核验）
- **Bitstream SHA256**: `0735b0dfc381c774310911cc225295f94d7310277b01da00f743971c514e7f95`
- **应用镜像**: 4,516,188B，SHA256 `6872515248f6d3234aec32c37ed62b3a555ac110d588c6e0a02599693a42d672`
- **完整验证**: DDR下载/读回一致，主菜单10条报告均60FPS

### 性能基准 (固定B@384敌人，同固件同板)
```
原始硬件 → 本轮硬件：
- FPS:   44.37 → 51.72 (+16.6%)
- cpf:   22.537ms → 19.337ms (-14.2%)
- p05:   40.00% → 0.01%  (读地址等待几乎消除)
- p00:   83.20% → 71.04% (引擎占空率下降)
```

读流水线内部开关：43.72 → 51.71FPS (+18.26%)
写流水线内部开关：47.46 → 52.44FPS (+10.47%)
**三个收益不可相加，跨固件结果无法混用**

### 资源优化成果
| 资源 | 原始 | 本轮 | 释放 |
|-----|------|------|------|
| FF触发器 | 33,209 | 16,203 | 51.3% |
| LUT4组合 | 32,351 | 19,060 | 41.1% |
| RAM块 | 241/256 | 235/256 | 20块 |
| 布局XLR | - | 29,408/60,800 | 48.37% |
| 时序 | - | setup+0.460ns, hold+0.026ns | PASS |

## 主要修复内容

### 1. 串行化瓶颈 (axi_render_target)
- **问题**: DMA禁用tile后，包装器仍逐笔等待RLAST/B，阻断下游读流水线
- **修复**: 顶层设置TILE_BUFFER=0，包装器直通，消除等待
- **收益**: p05从40%→0.01%，同固件FPS+16.6%

### 2. 计数器正确性 (PER1)
- **问题**: 同步RAM/APB读取早于数据，可读到旧值；待进位快照不完整；在途计数回绕
- **修复**: RAM取数状态机重做，低位与进位同拍快照，3bit在途计数
- **收益**: 性能采样准确，无虚假数据

### 3. 仲裁器竞态 (axi_read_mux)
- **问题**: ARVALID反压时，优先级升级导致ARADDR改变，产生错误请求
- **修复**: 锁定已选请求，优先级仅用于选择下一笔事务
- **收益**: 无多余AXI请求，读通道清洁

### 4. 常量截断 (blit_queue)
- **问题**: 4bit常量16在16槽索引中被截成0，产生重复命令
- **修复**: 改为5bit常量
- **收益**: 命令正确发行

### 5. 缓存一致性 (visual_identity)
- **问题**: 软件参考快路径忽略软件模式标志，误发DMA，导致参考与硬件不一致
- **修复**: 软件模式及无affine时走CPU参考路径
- **收益**: 像素审计零差异（B/L/I + 9技能 12张全过）

### 6. 输入处理 (诊断开关)
- **问题**: identity诊断分支吞掉F键，菜单无法进入、奖励无法领取
- **修复**: 诊断开关移到`!`键，F/f恢复正常确认功能
- **收益**: 菜单/选关/战斗/暂停/恢复全流程通过

### 7. 资源释放 (tile包装器 + 存储优化)
- **禁用tile包装器**: 释放20块RAM、去掉控制逻辑
- **桥读/写存储**: 去掉无意义数据清零，用同步RAM推断，PER1高位成功推断
- **收益**: FF↓51.3%, LUT↓41.1%, RAM↓7.8%

## 完整验证结果

### RTL回归 (17/17全过)
- tb_mux / tb_mux2 / tb_bridge2 / tb_bridge_read / tb_bridge_stream / tb_bridge_wr
- tb_blit / tb_blit2 / tb_queue / tb_affine / tb_fetch / tb_perf_apb
- tb_mux_protocol / tb_target_pipeline / tb_affine_bridge(PIPE=1) / tb_bridge / tb_integration
- 修复的测试台在原始/优化RTL均通过

### 像素审计 (13/13全过)
- 9技能场景 (00-08_bothside/bouncing/chain/circular_attack/circular_motion/four_corner/inside_scope/random/to_nearest)
- 3标准场景 (B_fixed / L / I)
- 1复测 (B_final)
- 跨硬件世界区202,240像素零差异；HUD仅44像素FPS字形变化

### 主机测试 (WSL下全过)
- ASan+UBSan严格模式(-fno-sanitize-recover=all) EXIT=0
- 1248个实际渲染XP案例、576缓存命令
- 所有游戏逻辑/物理/渲染路径验证通过

### 输入流程 (28条完整报告)
- 场景: 0→1→2→4→7→4
- idf始终1、underflow=0、axi_errors=0
- 菜单选择/选关/战斗/暂停/恢复验证通过

### 180秒压力测试 (N后期)
```
109条完整报告，37个相邻连续战斗区间 (77.1秒):
- 绘制: 28.79FPS (范围 22.36~54.55)
- 逻辑: 59.99Hz (无限幅)
- 敌人: 最多310个、512掉落、最长取行34.11us
- 错误: 欠载=0、AXI=0、logic_clamps=0

逻辑分解:
- sim_ticks: 13.30ms (逻辑计算)
- world_ticks: 17.20ms (世界渲染)
- hud_ticks: 4.16ms (HUD渲染)
- trail_ticks: 2.94ms (包含于world，不重复相加)
```

## 剩余瓶颈分析

### 硬件层 (无法靠C语言解决)
1. **引擎硬底**: se1+se2+se4+se5 ≈ 18.4ms ≈ 54fps理论上限
   - 受架构制约，需RTL改动（读流水线在途深度/缓冲）

2. **DDR读通道饱和**: shared_read_gap 38.36% of engine_busy
   - 物理shared读仅一条，延迟/在途受限非带宽受限
   - RDP2提到2在途只降p0a(producer_buffer_wait) 5.85%，不降p15

3. **写地址等待**: narrow_aw_wait 8.01% of engine_busy
   - 写突发排队竞争，需AXI写通道优化

### CPU层 (空间受限，递减收益)

1. **提交路径**: wshad 6.86ms + wbody 8.58ms (40%的总帧时间)
   - 每条命令读改写16字节描述符
   - ring每16条命令一次整D-cache冲刷（0x500f），冷启动成本高
   - 片上bss仅余936B，优化空间极限

2. **排序**: wsort 1.53ms (约8%帧时间)
   - 引擎内实际工作0.28ms，CPU空等1.2ms
   - 已缓存18位深度键(sort_kc)，排序本体无低挂果实

3. **vidcache**: 3584B在DDR，每实例命中需访问一行
   - 搬片上需瘦身(dv/ru两字段恒0可压缩) 或按28类敌人紧凑索引
   - 收益预估+1-2% FPS

4. **skey0/skey1**: 7KiB排序键数组
   - 片上无容纳空间，搬片上需算法改进
   - 优先级低

### CPU理论上限
- 引擎空转17.4% ≈ 3.9ms可消除 → ~53fps天花板
- 现在44fps的51.72fps提升已接近C语言的极限
- 再压1.5ms最多推到~47fps，60fps必须动RTL

## 已验证无效或反效的优化

1. **缩OCR 64→32KiB换cache** ❌ 净负
   - 热代码~29KB + 热数据/bss~13KB + 栈~11.7KB = 54KB
   - 缩到32KB要把24KB搬回DDR，放大已被证明最贵的项

2. **增大D-cache** ❌ 无用
   - ring每16条命令一次整cache冲刷(0x500f)，D-cache再大也挡不住冷启动
   - 本核只译出整cache版本，无选择

3. **I-cache优化** ❌ 指令取指不是瓶颈
   - 搬ring_slot/ring_commit到片上.hot零收益（噪声内偏负）
   - I-cache已足够保住热行

4. **黑色阴影提前提交** ❌ 不逐位等价
   - pixel_operator.v用无舍入floor(n/255)
   - 不同alpha叠加顺序可差±1（死亡阴影alpha逐帧变、光环彩色）

5. **删HUD重复文字pass** ❌ 不存在重复
   - pass1(ui_text=0)画DMA几何，pass2(ui_text=1)画文字
   - @键(hud_skiptext)验证：跳过GPU字形后HUD文字整体消失

## 当前限制

- ✅ 固定B@384敌人: 51.72FPS (未满60FPS)
- ✅ 后期N动态: 28.79FPS (逻辑与渲染耦合)
- ✅ 菜单/选关: 60FPS (无压力)
- ⚠️ 不能外推: 固定B的结果不代表所有场景全程60FPS

## 文件清单

### 主要修改
- rtl/axi_render_target.v (TILE_BUFFER参数)
- rtl/axi_bridge_128.v (读/写存储同步RAM)
- rtl/perf_monitor.v (PER1同步RAM取数)
- rtl/axi_read_mux.v (mux反压保持)
- rtl/blit_queue.v (常量5bit)
- firmware/render.c (visual_identity快路径、sort_kc、提交热路径)
- firmware/hw.c (命令计数片上.bss、PER1读取)
- firmware/main.c (诊断键改!)
- firmware/game.c (输入分发修复)
- scripts/test_rtl.py (包含修复测试)
- tests/tb_bridge.sv / tb_integration.sv (修复测试驱动)

### 证据汇总
- `logs/audit_20260918/verified_result.json` - 完整验证汇总
- `logs/audit_20260918/baseline/current.tar.gz` - 修改前工作树
- `logs/frames/audit20260918_*.audit.log` - 13次像素审计
- `logs/audit_20260918/final_B_uart.log` - 最终B场景报告
- `docs/performance-audit-20260918.md` - 详细审计文档

### 验证命令

```bash
# 主机测试 (WSL Ubuntu-24.04, gcc 13.3)
wsl -e bash -lc "cd /mnt/c/Users/31212/Desktop/riscv_hdmi/riscv_hdmi && python3 scripts/test_kit.py"

# RTL测试 (17项，约30-50分钟)
python3 scripts/test_rtl.py

# 只改C时编译下载
MSYS_NO_PATHCONV=1 cmd.exe /d /c 'scripts\efinity_exec.cmd python scripts\dev.py --boot --observe 26 --keys 2:b --log logs/my_B.log'

# RTL完整集成 (单项900秒超时)
python3 scripts/test_rtl.py --timeout 900 tb_integration
```

## 交接状态

- ✅ 所有主要错误已修复且验证
- ✅ RTL 17/17通过，像素审计 13/13通过，主机全过
- ✅ 版本核验: FPGA_REVISION=0x26091801
- ✅ 资源回收: FF↓51%、LUT↓41%、RAM↓8%
- ✅ 性能基线: 同固件A/B +16.6%、读流水线 +18.26%
- ✅ 交接文档已更新: AGENTS.md / HANDOFF.md / 本文件
- ❌ 未写Flash（下次需用户明确要求）
- ❌ 未提交/推送（原有改动需保留）

**工程状态: 稳定版本，可继续开发、测试或部署**

---

*报告生成时间: 2026-09-18*  
*工程目录: C:\Users\31212\Desktop\riscv_hdmi\riscv_hdmi*  
*WSL路径: /mnt/c/Users/31212/Desktop/riscv_hdmi/riscv_hdmi*
