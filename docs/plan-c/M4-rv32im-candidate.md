# 无 FPU SoC 候选核验

用户已确认翼板修复版正常，继续完成剩余整数化和移除 FPU。

## 隔离生成

沿用 `scripts/generate_rr_soc.py` 的 Efinity 官方 IPM RPC 流程，增加 `--no-fpu` 参数，不自建 RTL 内核。

命令（Efinity setup 环境中）：

```text
D:\Efinity\2026.1\python311\bin\python.exe scripts\generate_rr_soc.py --no-fpu --custom-instruction --out logs\rr_soc_rv32im
```

生成日志 `tmp/gen_soc_rv32im.log`，结果 GenerateIP ok，候选目录 `logs/rr_soc_rv32im/ip/soc`。

- 与活动 `ip/soc/settings.json` 比较，conf 仅 `FPU` 从 `1'b1` 变为 `1'b0`。
- I-cache 16 KiB/4 路、D-cache 4 KiB/1 路、OCR 32 KiB、CFU 保持开启。
- 候选 `EfxSapphireSoc.v` 不含 `FpuCore`，仍含 `cpu0_customInstruction` 端口。
- 网表 SHA256：`cc06533651c00454cee586de0601c89bd6cf1b2cef45ea5fbb2f5388284ad95d`。

这只证明候选生成及静态配置正确，尚未证明实现资源、时序或板上行为。当前活动 IP 仍为 F-only，等待软件完成零浮点门禁后再替换。

## 回退文件

`tmp/rv32im_rollback/` 保存活动 `ip_soc/`、位流和配置 hex，`manifest.json` 记录身份。

- 旧 bit 3,043,485 B，SHA256 `445df68a0fda8200f663307fe2f29f5aed50643db215dc849afe947b577bfc52`。
- 旧 hex 文本 3,043,545 B，SHA256 `df3a9fdd0dba33b09307068c5498f0612747dac5086b138cbd408c4e611f6b33`。
- 板上翼板修复 app 的独立 Flash 回读在 `logs/flash_20261023_010635/app_readback.hex`，SHA256 见 STATE。软件构建会覆盖 firmware/build，不应把新构建误认为板上旧应用。

## 后续验收

1. 软件必须同时满足 RV32IM 构建、可达函数无软浮点调用、ELF 无浮点指令；仅能用软浮点链接不算完成。
2. 换活动 IP 后重新跑应用/boot 初始化，再编译位流；不能复用旧 OCR 初始化。
3. map/pnr/pgm、资源/时序通过后记录 bit/config/app 三者 SHA256。
4. 更新配置时按既定 Flash 流程写配置及应用，并分别独立逐字节回读。
5. 五游戏热运行回归与冷启动分开记录，冷启动只由用户确认。
