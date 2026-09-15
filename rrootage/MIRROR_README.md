# rrootage/ —— rRootage 引擎源码的**仓库内镜像**

`board/` 是这个仓库的根（Efinity 工程）。但本项目的另一半——游戏逻辑、仿真器、
构建脚本、文档——在仓库外的 `../`（即 `rrootage_engine/`）：
`sim/ firmware/ tools/ docs/ README.md`。工程根不是 git 仓库，所以那些文件不入库就会丢。

这里保存它们的一份**源码镜像**，让整份工作都在同一个分支（`game/rrootage`）里。

## 同步

```bash
# 在 rrootage_engine/ 下执行（仓库根 board/ 的上一级）
python board/tools/sync_rrootage_src.py          # 复制/更新镜像
python board/tools/sync_rrootage_src.py --check  # 只报告差异（提交前检查用）
```

**权威副本始终是仓库外的 `rrootage_engine/`**：构建、跑仿真、上板都在那边做。
改完源码后跑一次同步脚本再提交即可；`--check` 会在有差异时返回 1。

## 镜像范围（只同步源码）

| 来源 | 扩展名 |
|---|---|
| `sim/` | `.c .h .md` |
| `firmware/` | `.c .h .S .ld .sh .ps1` |
| `tools/` | `.py .c .h .md .txt` |
| `docs/` | `.md` |
| 顶层 | `README.md`、`工作交接_*.md` |

**不同步**：构建产物与二进制（`*.exe`、`firmware/build/`、`sim/barrage/`、`firmware/assets/`）、
第三方参考实现（`sim/ref/`，BulletML 的 C++ 参考实现，仅供对拍）、`__pycache__`、`art/`、`art2/`。

## 注意

- 本目录**不是**构建目录，不要在这里编译或改文件（改了会被下一次同步覆盖）。
- 本文件（`MIRROR_README.md`）不在同步范围内，不会被覆盖。
- 本轮的引擎改动与验证结论记录在 `../AGENTS.md`（2026-09-15 第十二轮）与
  `docs/perf-results-2026091*.md`。
