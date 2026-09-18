# 当前交接：稳定环绕、图案拖尾、雷击加速与扫描预取

更新：2026-09-15。用户最新要求的环绕数量/角度、图案渐隐拖尾、雷击掉帧、背景和FPGA并行优化已实现，主机、RTL、上板验证通过；配置＋应用已固化Flash并独立读回、启动验证通过。未提交/推送。此前全局成长、视口伤害、无尽与奖励规则保留，历史交接见 `docs/history/handoff-growth-20260915.md`。

## 游戏与渲染

- 环绕法书原来按冷却重复生成独立多圈，持续时间重叠造成2/4数量交替和60/120度夹角。现在持续维护同一组，共用相位按65536/count等分；升级/进化下一逻辑帧调整数量、伤害、半径、尺寸和颜色。槽位暂满时保留已有法书并重试补齐，轨道/尺寸变化清旧拖尾，避免跳接。放射火球仍向外飞，按实际数量均分出射方向。
- 拖尾为3张真实技能图案残影，保存历史位置与朝向，按实际释放尺寸经Hermite曲线逐渐缩小，alpha最高88并渐隐，最长12游戏帧。16历史点替代32点，减少DDR状态；人物和敌人画在拖尾之上。
- 雷击索敌缓存每个候选距离；渲染每4源行按实际非透明范围精确分段，保持原逆矩阵/采样/混色。黄金软件继续整图绘制，可检出漏画和重复混色。
- 背景为草地层次、土斑、草簇、碎石和花点。确定性脚本 `scripts/build_scene_assets.py` 生成64KiB索引图，启动扩为256KiB ARGB放DDR `0x3a0000..0x3dffff`。FPGA整块复制，跳过被顶部HUD完全覆盖的44行；软件黄金仍画完整背景。每帧省112,640B背景读与同量写。

## FPGA与扫描故障

绘图前景/背景各四组256像素行块，采样/预读与前面行的混色/写出并行。flags[9]=1限制两组，0x9c=PIPE4；Y可同硬件A/B。所有完成继续等真实DDR B回应，错误先排空。16项命令队列、48KiB纹理缓存、三帧呈现、128位连续写及GPU文字保留。

初版在热加载后及L切场景时偶发HDMI欠载。干净Flash启动通过后切场景仍复现，排除了仅调试下载的解释。旧两行扫描缓存仅约44us取行余量；新硬件测到切场景取行66.88us，含其他测试累计最大70.71us。现在四行片上缓存提前三源行约133us预取，4项请求队列在DDR忙时继续收请求，避免单toggle漏请求。每帧仍只取360源行，每行5×512B，消隐预取0/1/2各一次；不增加扫描带宽。视频0x28为最长请求到完成周期（100MHz）、0x2c为行数，C报告scan_max/scan_banks。没有清除错误计数掩盖问题。

最终map/interface/pnr/pgm通过：RAM **255/256**、LUT **27124**、FF **25809**、DSP23；最小setup **+0.237ns**、hold **+0.026ns**，CPU100MHz setup **+2.116ns**。CPU OCR仍64KiB，无需生成32KiB IP。日志 `orbit2_scan4_flow.log`、`orbit2_scan4_log` 及对应rpt。

## 实测性能

最终4502532B应用＋最终四行扫描硬件，同一固定画面60秒三段A/B，切换混合报告剔除，无抓图混入，欠载/AXI全部0：

| 场景 / 开关 | 关闭 / 两组 | 开启 / 四组 | 提升 |
| --- | ---: | ---: | ---: |
| 256敌人＋12雷击，E精确分段 | 34.5489 FPS | 38.6923 FPS | 11.9928% |
| 同雷击场景，Y绘图行块2→4 | 38.4466 FPS | 38.7097 FPS | 0.6843% |
| 固定384敌人，Y绘图行块2→4 | 34.3452 FPS | 34.4891 FPS | 0.4189% |

`orbit2_scan4_lightning/pipeline/enemies_uart.json`；稳定报告10/24、11/24、11/21。雷击引擎2,338,256→2,021,728周期/帧，采样886,591→649,700像素/帧，宽写268,294→212,082拍/帧。四组行块减少等空块的时间，但DDR响应仍限制吞吐，实际FPS收益较小；百分比不能相加。

180秒N后期诊断（8分钟/96级、六满级技能、512掉落）：99报告中72条连续战斗报告平均 **31.7297 FPS**，范围 **26.4706～46.1538**，最多306敌人、512掉落、104投射物，敌人/死亡绘制最多236次/帧。逻辑6.480ms、世界21.344ms（含拖尾3.513ms）、HUD3.639ms，引擎17.951ms；欠载/AXI0。结束game_frame33345，未到无尽边界。`orbit2_scan4_late_uart.log`、`orbit2_scan4_late_analysis.json`。本轮轨道、拖尾和地面改变负载，不能与上一轮growth的30.47FPS算同场景增益，重负载仍未60FPS。

## 正确性证据

- `orbit2_host.log`：ASan/UBSan全通过；新增1～13法书、长持续/短冷却、2000余帧移动/升级/进化、均匀相位与数量、拖尾范围更新；精确切片分区及原31波/全局成长/视口规则回归。最终 `orbit2_scan4_memory.log` 3项镜像测试通过。
- `orbit2_pipeline_affine.log`、`orbit2_pipeline_two.log`：四/两组各50黄金帧、48直接填充边界、反压/延迟B/异常排空恢复；max_inflight=4/2。`orbit2_queue.log`旧操作/顺序/回绕通过。
- `orbit2_scan4.log`、`orbit2_scan4_stall.log`各核对10,137,600输出像素、11显示帧、10呈现；后者11次80us延迟、最长取行8514周期，欠载/AXI0。相同测试两行模式在首个延迟即欠载：`orbit2_scan2_stall.log`为预期失败证据。旧独立tb_mux未纳入，不称全部历史测试通过。
- 最新DDR下载完整读回、缓存跳板/启动自检通过，下载前/排空后/清cache后/写入后/读回后均零错误：`orbit2_scan4_dev_load.log`、`orbit2_scan4_load.log`。随后20次L/R/B切场景、47报告零错误：`orbit2_scan4_transitions.json`。
- 九技能全32位审计均0，`logs/frames/orbit2_scan4_0*.audit.log`；固定12雷击整帧审计也0。总览 `orbit2_scan4_all_skills.png` 为RGB332串口预览，不是显示器实拍。完整批次日志 `orbit2_board_validation.log`。
- 保留此前失败：`orbit2_final_load.log`、`orbit2_lightning_pipeline_uart.log`、`orbit2_clean_lightning_uart.log`、`orbit2_scene_transition_probe_uart.log`。新硬件首次启动包装脚本将配置前旧程序错误也算入，因而报FAIL；独立解析新FLASH启动后的60报告全0，`orbit2_scan4_hardware_boot.json`。`run_on_board.py`已修复为仅验证新启动并保留完整原始UART。

## 当前镜像与固化

应用4502532B，含头4502564B，CRC32=606545785；boot1584B未改。hot_end=`f90087c0`、bss_end=`f900c718`，44KiB热点/状态区余2280B；ddr_bss_end=`00c9ab00`。镜像SHA256在 `logs/orbit2_verified_images.json`。

最终固化（2026-09-15 15:23验证）：配置918,672B写于0，应用4,502,532B（含头4,502,564B，CRC32=606545785）写于0x200000；两分区均备份、写入并独立读回一致，末尾8KiB存档未写。`logs/flash_20260915_151822/`、`logs/orbit2_scan4_flash_boot_uart.log`、`logs/orbit2_scan4_flash_result.json`：Flash→DDR→OCR、CRC、8项自检、10组完整报告通过，欠载/AXI均0。中文主菜单scene0/frame0/rx0、60FPS，BUF3/GPU文字/四组绘图行块/四行扫描启用，诊断关闭，COM22已释放。存档金币20157、解锁7（3角色）；boot1584B未改。使用`--unchanged-status-guard`，SHA256见`logs/orbit2_verified_images.json`，独立读回SHA见`logs/orbit2_scan4_flash_readback.json`。物理断电冷启动未测。

中间应用备份/写入记录 `logs/flash_20260915_143248/` 保留，最终以15:23验证的组合为准。完整色深环绕/背景预览：`logs/frames/orbit2_scan4_orbit_rgb.png`（JTAG读前帧，非显示器实拍）。

## 维护与限制

COM22@230400独占。L固定雷击、B固定384敌人、V轮流九技能、N后期诊断；E切雷击分段、Y切绘图行块2/4。R退出诊断。正式开机诊断关闭；用户双击Play.bat。只改C/素材仍用dev.py直接下载DDR，--attach才不下载，不重新综合布线。

备份 `logs/before_orbit_stamps_20260915_135140.tar.gz` 为本轮起点；`logs/orbit2_before_scan_guard.tar.gz` 为增加四行扫描前配置。未提交/推送。物理冷启动、显示器动态观感仍未实测；数字流与板图审计不代表Unity视觉逐像素等价。音频和源包缺失GUID等已知差异见 `docs/kit-port-status.md`。
