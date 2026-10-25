"""Package real board results; PNG conversion preserves framebuffer RGB pixels."""
from pathlib import Path
import argparse
import hashlib
import json
import shutil
import zipfile
from PIL import Image

ROOT=Path(__file__).resolve().parents[1]
SOURCES=['docs/file-index.md','firmware/solid_barrage.c','firmware/game.h','game_center/firmware/hub.c',
         'scripts/build_firmware.py','scripts/measure_solid_barrage.py',
         'scripts/package_solid_barrage.py','scripts/publish_solid_barrage.py','tests/test_solid_barrage.c',
         'tests/test_solid_barrage_measure.py']

def main():
    ap=argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--out',type=Path,required=True)
    args=ap.parse_args();out=args.out.resolve()
    data=json.loads((out/'results.json').read_text(encoding='utf-8'))
    image=Image.open(out/'solid_bullets.bmp').convert('RGB')
    assert image.size==(640,480)
    raw=(out/'solid_bullets.bgra').read_bytes()
    assert len(raw)==640*480*4
    expected=Image.frombytes('RGBA',image.size,raw,'raw','BGRA').convert('RGB')
    assert expected.tobytes()==image.tobytes()
    image.save(out/'solid_bullets.png')
    assert Image.open(out/'solid_bullets.png').tobytes()==expected.tobytes()
    image.resize((1920,1440),Image.Resampling.NEAREST).save(out/'solid_bullets_3x.png')
    # The HUD is added after all measurements and is not timed.
    # The remaining lower screen contains only the two opaque scene colors.
    assert set(image.crop((0,120,640,480)).getdata())<={(0,0,0),(64,224,255)}
    for name in SOURCES:
        target=out/'source'/name;target.parent.mkdir(parents=True,exist_ok=True)
        shutil.copyfile(ROOT/name,target)
    shutil.copyfile(ROOT/'firmware/build/blit.bin',out/'application.bin')
    assert (out/'application.bin').read_bytes()==(ROOT/'logs/ddr_readback.bin').read_bytes()
    assert hashlib.sha256((out/'application.bin').read_bytes()).hexdigest()==data['application_sha256']
    rows=[]
    for r in data['summary']:
        h,c,a=r['hardware'],r['cpu'],r['hardware_after']
        rows.append(f"| {r['size']}×{r['size']} | {r['max_n']} | {h['fps']:.4f} / {a['fps']:.4f} | {c['fps']:.4f} | {h['elapsed_seconds']:.6f} | {c['elapsed_seconds']:.6f} | {h['work_ms']:.5f} | {c['work_ms']:.5f} | {r['wall_time_ratio']:.3f} |")
    table='\n'.join(rows)
    text=f'''# 640×480 黑底纯色移动弹幕：60 FPS 数量扫描及同数量 CPU 对比

采集时间：{data['captured_at']}。目录名沿用首次准备日期，实际采集时间以此字段为准。

弹体是完全不透明的青色正方形（ARGB ff40e0ff），背景纯黑（ff000000）。测量窗口没有 HUD、贴图、角色、敌人、技能、阴影或游戏逻辑。每帧包含弹体移动、清整屏、N 个方块填充、缓存同步及双缓冲呈现。尺寸不同的弹体必须分别报告数量上限。

| 弹体像素 | 通过复测的数量 N | HW 前/后 FPS | CPU FPS | HW 60 帧秒 | CPU 60 帧秒 | HW 工作 ms/帧 | CPU 工作 ms/帧 | 呈现耗时倍数 CPU/HW |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|
{table}

## 数量边界的含义

仅扫描硬件在 60 FPS 下的数量，未扫描 CPU 的 60 FPS 上限。每档从 256 开始倍增，再二分至相邻数量；候选数量须通过三次独立的 60 帧窗口，然后进行 HW→CPU→HW。若前后硬件窗口有错过刷新，数量递减 1、再重复三次确认和配对测试，直至前后两段均通过。所有拒绝的候选与失败窗口均保留在 uart.log 和 results.json 中。

临界值有少量运行时波动，因此表中的 N 是本次扫描中完成重复确认及前后验证的最高候选，不是所有未来运行、任意运动轨迹的绝对保证。相邻 N+1 偶尔也可能通过短窗口；逐次成功/失败及更高候选记录见原始 JSON。没有删除失败记录或通过改画面数字调整结果。

每段预热 10 帧，正式测量 60 个实际呈现帧。硬件通过条件是错过刷新为 0、平均帧工作不超过 1/60 秒、显示欠载及 AXI 错误为 0。名义 CPU/计时频率 100 MHz；64 位周期计数计算墙钟与 FPS。呈现耗时包含 VBlank 等待，帧工作时间不含该等待，两者分别报告。

## CPU 对比公平性

每段重新用 seed=71342ab9 初始化相同 N 个弹体，执行相同 70 步运动，CPU 与硬件按帧序号重放同一位置序列。移动速度为每轴每帧 1–3 像素，遇边界反弹。CPU 较慢时实际每秒运动距离也较小，不能把不同墙钟时刻画面当作相同测试帧。

硬件每帧是一条全屏黑色 FILL 加 N 条方块 FILL，CPU 使用实际逐像素写入，不调用绘图引擎。采集器校验 CPU 引擎周期/命令数为 0，硬件命令数为 N+1。三段初始/结束完整对象状态哈希一致，CPU 和返回硬件的最终 640×480 像素均与保存的硬件参考帧逐像素相同（差异 0）。

## 复现与证据

加载应用后在大厅按 8，自动跑五档。命令：`python scripts/measure_solid_barrage.py --out <输出目录>`。开始运行前让板卡停在大厅，测量期间禁止 JTAG 读写/截图。结束后进入协作暂停，可抓取前台显存；空格返回大厅。对象池上限 65536，本轮扫描未达到池上限。

`solid_bullets.bmp`/`.bgra` 是测量完成后真实前台帧，显示 4×4 弹幕及结果 HUD；HUD 在停表后才绘制，MS 字段为整数截断，精确值以表格/JSON 为准。PNG 与原始 BGRA 的 RGB 逐像素相同；3x 仅最近邻放大。

`host_tests.log`：实际 C 实现的 ASan/UBSan 测试，验证五尺寸的全部像素、70 步确定性运动、65536 对象边界及通过判据。`parser_tests.log`：UART 所有截断位置、64 位时间和拒绝重试结果选择测试。`build.log`/`load.log`/`boot_uart.log` 为构建与加载证据；完整 DDR 回读与本应用字节一致。

应用 SHA256：`{data['application_sha256']}`。

沿用已配置位流 SHA256 `227b338aff2dff6fbdb5a08ef0f512233da7dd647c5ca65bee275ced8e7e5e1d`，未重新综合，未写 Flash。单独测试数据不并入幸存者战斗或旧验收结论。`uart_failed_boundary.log` 记录前一次采集解析中断后缺失部分记录且临界硬件复测失败的尝试，不作为最终结果；本次正式结果来自完整 uart.log。

发布只允许 feature/competition-demo-640x480，目录 docs/benchmarks/20261026/solid-bullets-60frames/；远端核对记录另存 cloud_verification.json，main 保持不变。
'''
    (out/'README.md').write_text(text,encoding='utf-8',newline='\n')
    files=sorted(p for p in out.rglob('*') if p.is_file() and p.suffix!='.zip' and p.name not in ('SHA256SUMS.txt','cloud_verification.json'))
    manifest=out/'SHA256SUMS.txt'
    manifest.write_text(''.join(hashlib.sha256(p.read_bytes()).hexdigest()+'  '+p.relative_to(out).as_posix()+'\n' for p in files),encoding='utf-8')
    with zipfile.ZipFile(out/'solid_barrage_evidence.zip','w',zipfile.ZIP_DEFLATED) as archive:
        for p in files+[manifest]:archive.write(p,p.relative_to(out).as_posix())
    with zipfile.ZipFile(out/'solid_barrage_evidence.zip') as archive:assert archive.testzip() is None
    print('Packaged RGB-exact screenshot, source, logs, application and evidence ZIP:',out)

if __name__=='__main__':main()
