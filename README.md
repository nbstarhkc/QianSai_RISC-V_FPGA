# RISC-V / FPGA 幸存者游戏

Ti60F225 上的 Sapphire RV32IM 软核运行裸机 C 游戏，自定义 FPGA 引擎完成 Fill、Copy、Alpha Blend、颜色键控和缓存式旋转/缩放绘图，HDMI 输出 1280×720@60 Hz。内部画面 640×360，双缓冲，2 倍整数放大。

游戏按用户提供的 **Survivors Roguelike Kit 1.7** 移植，现已支持简体中文。当前版本实现了主菜单、角色选择与购买、选关、永久强化、战斗、升级三选一、宝箱与进化、暂停及结算。技能旋转/范围缩放、六层双向飞刃、拖尾、进化染色、敌人摆动、受击闪光、脚底柔边阴影、减速光圈和死亡溶解已接入；部分 Shader 使用定点/低分辨率近似，详见 `docs/kit-port-status.md` 和 `docs/affine-engine.md`。

## 玩游戏

1. HDMI TX 连接显示器，USB 连接电脑与开发板。
2. 在本目录双击 **`Play.bat`**，点击出现的中文控制窗口。
3. 在 HDMI 显示器上观看游戏；电脑窗口负责键盘输入。

| 按键 | 功能 |
| --- | --- |
| WASD / 方向键 | 移动、切换菜单选项 |
| F / 空格 | 确认、领取奖励 |
| Q | 暂停 / 继续；在主菜单子页面返回 |
| R | 重新开始当前角色的游戏 |
| T | 切换硬件 / 纯 CPU 渲染 |
| O | 开关测试用自动移动，默认关闭 |
| ESC | 关闭电脑控制窗口 |

战斗中 **Q 打开暂停菜单**，WASD 选择“继续游戏”或“返回主菜单”，F 确认；结束本局另有确认，并保存已获得金币。升级和宝箱界面须先确认奖励，Q 不会丢弃这一局。板载三键对应左、右、确认；战斗中第三键为暂停。诊断串口另支持 G（无敌，默认关闭）、C（burst 128/32 切换）、P（抓帧并逐像素审计，会暂停运行约 11 秒）。

初始金币 5000、默认解锁战士；刺客和法师各 500 金币，来自原作配置。购买和结算自动保存到 Flash 独立存档区。初始金币只在没有有效存档时使用。

## 64 KiB RAM 如何运行大程序

```mermaid
flowchart LR
    FLASH[Flash：应用包] -->|启动器读取并检查 CRC32| DDR[DDR：程序和素材]
    PC[电脑编译 C] -->|JTAG 下载并完整读回校验| DDR
    DDR -->|启动时复制固定热点函数| OCR[64 KiB 片上 RAM]
    DDR <-->|硬件缓存未命中时取指 / 取数| CACHE[CPU 的 I-cache / D-cache]
    OCR --> CPU[Sapphire CPU]
    CACHE --> CPU
    CPU -->|有序命令队列| BLIT[FPGA 绘图引擎]
    DDR --> TEX[48 KiB 纹理缓存]
    TEX -->|旋转/缩放/着色| BLIT
    BLIT --> FB[DDR 双帧缓冲]
    FB --> HDMI[720p60 HDMI]
```

应用无需全部塞进片上 RAM。普通代码、只读图集、动画、中文字库和大实体数组留在 DDR；热点函数及少量状态放在 OCR。链接器为热点和 DDR 总容量分别做越界检查。CPU 的 4 KiB 指令缓存自动处理 DDR 取指未命中，OCR 本身是固定地址的快速存储区，不是自动换页缓存。

| 存储空间 | 地址 / 大小 | 用途 |
| --- | --- | --- |
| Flash | `0x000000` 起，2 MiB 以内 | FPGA 配置，含 1584 B OCR 启动器 |
| Flash | `0x200000` 起 | 32 B 校验头 + 独立应用镜像 |
| Flash | `0x7fe000..0x7fffff` | 两个 4 KiB 扇区的存档日志 |
| DDR | `0x00800000` 起，5 MiB | 应用加载镜像、普通代码、素材、实体状态 |
| OCR | `0xf9000000..0xf9000bff` | 启动器 |
| OCR | `0xf9000c00..0xf9000fff` | 启动栈 |
| OCR | `0xf9001000..0xf9001fff` | JTAG 缓存清理与重载跳板 |
| OCR | `0xf9002000..0xf900cfff`，44 KiB | 热点代码和小状态 |
| OCR | `0xf900d000..0xf900fdff` | 应用栈，栈顶 `0xf900fdc0` |
| OCR | `0xf900fe00..0xf900ffff` | 调试邮箱 |

DDR 显示区：FB0=`0x100000`，FB1=`0x200000`，每帧 `0xe1000` B，stride=2560；静态图集及必要镜像位于 `0x300000..0x38deff`，角色动画和特效直接从 DDR 应用区采样，不再逐帧复制到片上/流式缓冲。普通 Copy/Blend 访问 `[0x100000,0x400000)`；新增 op4 还可读取 `[0x800000,0xd00000)`，写入仍限于显示区。

## 改 C 后快速上板：不综合布线

本机环境变量：

```bat
setx EFINITY_HOME "E:\Efinity"
setx EFINITY_RISCV_TOOLCHAIN "E:\RISCV\toolchain\bin"
```

重新打开终端后，在工程目录的 **cmd** 执行一次环境初始化：

```bat
call "%EFINITY_HOME%\bin\setup.bat"
```

之后使用该终端执行：

```bat
rem 编译 C，下载到 DDR，完整读回校验，启动并观察
"%EFINITY_HOME%\python311\bin\python.exe" scripts\dev.py --boot --observe 25

rem 跳过编译，但仍重新下载现有 bin
"%EFINITY_HOME%\python311\bin\python.exe" scripts\dev.py --no-build --observe 25

rem 只控制/观察当前程序，不编译、不下载；抓图在发送按键和观察之后进行
"%EFINITY_HOME%\python311\bin\python.exe" scripts\dev.py --attach --observe 2 --grab --out logs\frames\current.bmp
```

当前应用 **4,429,212 B**，含完整离线溶解帧、技能层级、角色动画和中文字库。编译约 4～6 秒；4.43 MB 的 DDR 下载与完整读回约两分钟。旧 60 KB 程序约 1.9 秒，下载耗时随镜像大小增长。以上命令均不综合、不布线、不写 Flash。UART 为 **COM22 / 230400 / 8N1**；运行验证脚本前关闭键盘窗口，避免串口被占用。

构建产物：`firmware/build/blit.elf`、`blit.bin`、`app.flash.bin`、`boot.bin`、`reload.bin` 和 `layout.json`。应用最大 5 MiB，超过后需重新规划容量；当前并非无限分页方案。

## 固化 Flash

确认 DDR 运行正常后，在已初始化的 cmd 中执行：

```bat
rem 只更新应用分区，备份、写入、完整读回，再捕获 Flash 启动日志
"%EFINITY_HOME%\python311\bin\python.exe" scripts\verify_flash_boot.py

rem 仅在 FPGA 硬件 / OCR 启动器也改变时，连同配置分区一起更新
"%EFINITY_HOME%\python311\bin\python.exe" scripts\verify_flash_boot.py --configuration
```

板上 Flash 实测为 Winbond 8 MiB，JEDEC **EF6017**。通过 Efinity 的 JTAG-to-SPI Bridge 写入，不能使用未接线的 FTDI 直连 SPI 模式。脚本按分区备份、写后独立读回，再 JTAG 恢复游戏配置；不会覆盖末尾存档区。

**最终固化（2026-09-14）已完成**：4,429,212 B应用（含头4,429,244 B）在0x200000、806,900 B FPGA配置在0，两者备份后写入并独立读回完全一致。恢复游戏配置后，Flash→DDR→OCR启动通过，8项自检全0、至少10报告无欠载/AXI错误。日志 `logs/flash_20260914_183844/`、`logs/shadow_flash_boot_uart.log`；保留现有存档。物理断电启动仍未验证。

**验证边界**：恢复 FPGA 配置后，由 OCR 启动器读取 Flash 应用并运行可以自动检查；物理断电再上电仍需实测。板上 CRESET 没接 FTDI，软件无法代替按键或断电。

## 只有改硬件才编译 FPGA

双击 `scripts\open_project.cmd` 打开 `riscv_hdmi.xml`。用户已通过官方 IP 生成流程将 OCR 改为 **65536 字节**，无需再次改 IP。

```bat
scripts\build_fpga.cmd
```

此命令更新启动器 RAM 初值并执行 map/interface/pnr/pgm。改应用 C、翻译或素材时使用 `dev.py`。若重新 Generate IP 覆盖了 RAM 初始化文件，再运行 `scripts\build_firmware.cmd --init`，然后编译硬件。

现有硬件包含 16 项有序绘图命令队列、48 KiB 纹理缓存、逆矩阵采样和 RGBA 乘色/RGB 加亮流水线、32→128 位 AXI 桥及扫描输出优先仲裁。实测 SoC 的 128 位 DDR 主口不支持 4 字节窄传输，因此宽度桥必须保留。720p 下默认 burst cap=128；1080p 的旧结论不能套用。

## 素材、汉化和验证

- `scripts/export_kit.py`：从原 ZIP 的 GUID / sprite rect / YAML 导出 9 技能、14 属性、28 敌人、31 刷怪组、3 角色和永久强化表。
- `scripts/bake_kit_player.py`：烘焙三角色 Idle / Run 骨骼动画，各动作 8 帧。需要 Pillow、PyYAML、psd-tools。
- `firmware/locale/zh_CN.json`：102 条简体中文翻译。修改后运行 `python scripts/build_font.py` 再编译 C；需 Pillow。
- 字库为文泉驿微米黑 16×16，只打包实际使用的 216 字、6912 B 位图，留在 DDR。许可证在 `art/fonts/`。
- 原作 MIT 声明与素材追溯：`art/kit/LICENSE`、`art/kit/manifest.json`。旧 Demo 素材不参与本版本渲染。
- 特效导出：`scripts/export_kit_effects.py`（需要 Pillow、PyYAML、numpy），柔边阴影烘焙在 `scripts/kit_shadows.py`；新增素材/参数清单在 `art/kit/effects/manifest.json`。
- 主机回归：`python3 scripts/test_kit.py`（ASan/UBSan）及 `tests/test_memory_image.py`。板测工具：`scripts/verify_kit_board.py`（测试无敌/自动移动，运行完整波次）、`scripts/verify_flash_boot.py`。

本轮新增 AFF1 的仿真已覆盖矩阵采样、颜色混合、缓存一致性与长 AXI 读；主机 ASan/UBSan 覆盖视觉生命周期和全部31组刷怪。板上逐技能全帧审计及高人口性能结果见 `HANDOFF.md`。缓存收益以同一个冻结384敌人场景对比，模式切换后第一条混合统计被剔除；普通战斗与抓帧造成的阻塞分开报告，不能将短时60FPS外推为全场景表现。

最终柔边阴影版本在固定384敌人场景中，纹理缓存开启为 **20 FPS**，每命令强制重读纹理为 **15 FPS**；引擎周期减少约 **27.6%**、工作峰值减少约 **16.7%**，两者欠载/AXI均0。这不是全场景60FPS。详见 `logs/shadow_final_benchmark.json`。

最终180秒实战测试max300敌人/max325可见，欠载/AXI均0；低负载60FPS、高负载主要30FPS，有真实掉帧，未通关。

地面阴影预览（实际DDR前帧，RGB888）：`logs/frames/shadow_rgb.png`；九技能总览：`logs/frames/shadow_all_skills.png`。

当前功能差异、长测与 Flash 最终结果见 `docs/kit-port-status.md` 和 `HANDOFF.md`；老地址与老玩法记录归档在 `docs/history/`，不可作为当前操作步骤。

新增 AFF1 配置的 map/interface/pnr/pgm 全部通过：RAM **244/256**，最小 setup slack **+0.300 ns**、hold **+0.026 ns**。CPU 片上 RAM 仍为 64 KiB。完整板测、缓存性能对比和 Flash 状态见 HANDOFF。


## 云端与已验证镜像

源码同步到私有仓库 `nbstarhkc/QianSai_RISC-V_FPGA` 的 `main`。本版预编译镜像与验证记录见 [v2026.09.14-affine](https://github.com/nbstarhkc/QianSai_RISC-V_FPGA/releases/tag/v2026.09.14-affine)。下载发布附件，按包内说明将 `outflow/` 与 `firmware/build/` 放回同版本源码目录，即可使用现有下载/Flash工具，无需重新综合。压缩包附 SHA256 清单、完整色深阴影截图、九技能审计、性能与 Flash 启动记录；不包含个人存档或旧Flash备份。
