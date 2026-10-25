"""Package the separate 60-frame board comparison without editing its pixels."""
import hashlib
import json
from pathlib import Path
import shutil
import zipfile

from PIL import Image

ROOT = Path(__file__).resolve().parent.parent
OUT = ROOT.parent / 'simple_barrage_benchmark_20261025'


def main():
    pair = json.loads((OUT / 'pair_results.json').read_text(encoding='utf-8'))
    limit = json.loads((OUT / 'limit_results.json').read_text(encoding='utf-8'))
    hw, cpu, again = pair['results']
    assert hw['n'] == cpu['n'] == again['n'] == 383
    assert hw['pass_60fps'] and again['pass_60fps'] and not cpu['pass_60fps']
    assert len({r[k] for r in pair['results'] for k in ['scene_begin', 'scene_end']}) == 1
    good = [r for r in limit['results'] if r['n'] == 383]
    bad = [r for r in limit['results'] if r['n'] == 384]
    assert len(good) == len(bad) == 3
    assert all(r['pass_60fps'] for r in good) and all(not r['pass_60fps'] for r in bad)
    binary = (ROOT / 'firmware/build/blit.bin').read_bytes()
    assert binary == (ROOT / 'logs/ddr_readback.bin').read_bytes()
    assert hashlib.sha256(binary).hexdigest() == pair['application_sha256'] == limit['application_sha256']
    (OUT / 'application.bin').write_bytes(binary)
    for source in (ROOT / 'logs/simple_barrage_20261025').glob('max383_hw_cpu.*'):
        shutil.copy2(source, OUT / source.name)
    image = Image.open(OUT / 'max383_hw_cpu.bmp').convert('RGB')
    raw = (OUT / 'max383_hw_cpu.bgra').read_bytes()
    assert image.size == (640, 480)
    assert image.tobytes() == Image.frombytes('RGBA', image.size, raw, 'raw', 'BGRA').convert('RGB').tobytes()
    image.save(OUT / 'max383_hw_cpu.png')
    image.resize((1920, 1440), Image.Resampling.NEAREST).save(OUT / 'max383_hw_cpu_3x.png')
    for name in ['fwload.log', 'ddr_launch.log']:
        shutil.copy2(ROOT / 'logs' / name, OUT / name)
    sources = ['firmware/game.c', 'firmware/main.c', 'firmware/render.c', 'firmware/hw.c',
               'firmware/display.h', 'firmware/kit/demo.c', 'firmware/kit/demo.h',
               'firmware/kit/runtime.h', 'firmware/kit/runtime.c',
               'tests/test_storm.c', 'tests/test_game_input.c', 'tests/test_simple_barrage_measure.py',
               'scripts/measure_simple_barrage.py', 'scripts/package_simple_barrage.py']
    for name in sources:
        target = OUT / 'source' / name
        target.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(ROOT / name, target)
    summary = {'max_60fps_population_for_fixed_scene': 383,
               'rendered_elements_including_8_key_sprites_and_player': 392,
               'first_failing_adjacent_population': 384,
               'boundary_repeat_count': 3,
               'hardware_seconds_for_60_frames': hw['elapsed_seconds'],
               'cpu_seconds_for_60_frames': cpu['elapsed_seconds'],
               'presented_time_ratio': cpu['elapsed_seconds'] / hw['elapsed_seconds'],
               'frame_work_ratio': cpu['work_ms'] / hw['work_ms'],
               'same_simulation_state_hash': f"{hw['scene_begin']:08x}",
               'image_equals_raw_framebuffer': True,
               'application_readback_matches': True,
               'application_sha256': pair['application_sha256'],
               'bitstream_sha256': hashlib.sha256((ROOT / 'outflow/riscv_hdmi.bit').read_bytes()).hexdigest()}
    (OUT / 'summary.json').write_text(json.dumps(summary, ensure_ascii=False, indent=2), encoding='utf-8')
    table = '\n'.join(f"| {label} | {r['n']} | {r['frames']} | {r['elapsed_seconds']:.8f} | {r['fps_exact']:.8f} | {r['work_ms']:.5f} | {r['engine_ms']:.5f} | {r['miss']} |"
                      for label, r in [('硬件（切换前）', hw), ('CPU 软件', cpu), ('硬件（切换后）', again)])
    report = f'''# 独立简单弹幕：硬件 60 FPS 数量上限及同状态 CPU 对比

## 结论

固定初始化画面、640×480、10 帧预热、60 帧完整呈现窗口：本轮测得硬件最高通过数量 **N=383**，重复三次均零错过刷新；相邻 **N=384** 重复三次均失败，错过刷新分别为 {', '.join(str(r['miss']) for r in bad)}。

N 是主体精灵池数量，使用三种现有敌人贴图（3/10/17），不是纯点状子弹数量。另外绘制 8 个 64×64 透明/色键测试精灵及 1 个角色，总元素 **392**。未运行战斗、技能、掉落或躲避收集逻辑。背景、阴影、动画姿态、绘图特效和 HUD 仍计入整帧成本，不是仅测引擎像素吞吐。

| 后端 | 主体 N | 呈现帧数 | 总墙钟秒 | 实际 FPS | 平均帧工作 ms | 引擎 ms/帧 | 错过刷新 |
|---|---:|---:|---:|---:|---:|---:|---:|
{table}

同样 60 帧，CPU 呈现墙钟耗时为硬件的 **{summary['presented_time_ratio']:.4f} 倍**；平均帧工作耗时比为 **{summary['frame_work_ratio']:.4f} 倍**。前者含呈现同步等待，后者不含 VBlank 等待，两种指标不混用。CPU 引擎时间为 0，确实走 CPU 软件绘图。三段显示欠载和 AXI 错误均为 0。

## 相同条件与测量定义

最终对比采用同一冻结世界，HW→CPU→HW 保持数量、坐标、相机、动画相位、透明测试精灵和所有模拟状态不变。三段测量前后状态哈希均为 `{summary['same_simulation_state_hash']}`；模拟帧均为 0。不是把硬件运动一段时间后的画面直接与较慢 CPU 的不同画面相比。

只扫描硬件的 60 FPS 数量上限，没有扫描 CPU 的 60 FPS 数量上限。每段正式窗口 60 个已呈现帧，预热 10 帧不计入；冻结状态哈希在首个预热帧建立，后续 9 个预热帧吸收缓存影响；最终哈希在停表后读取。100 MHz 标称计时，elapsed_hi/lo 合并为 64 位墙钟周期，FPS=frames×100000000/elapsed。通过条件为 miss=0 且平均工作周期≤1666667。所有 JTAG/截图均在性能测量结束后执行。

这是该固定画面、固件、分辨率和渲染选项下的实测边界，不是任何位置、任何动画或任何尺寸弹幕的通用最大值，也不等于长时稳定性认证。

## 运动场景单独保留，不与上述结果合并

`scan_results.json`：运动场景两轮逐 4 粗扫均为 N=324 通过、N=328 失败。`fine_results.json`：从初始化状态分别重开 N=324..328，随后各测三次 60 帧，此短窗口中均能通过。两种过程的精灵位置、相位与运行时长不同，因此不把“粗扫上限 324”或“短窗 328 通过”描述成同状态最终上限。最终比较仅引用 `limit_results.json` 与 `pair_results.json` 的冻结同状态结果。

## 复现

加载本包应用（不重新综合，不写 Flash）后：大厅按 1，幸存者内按 0 进入独立弹幕；`:` 重置到硬件 N=64，`}}`/`{{` 每次增/减 4，`>`/`<` 每次增/减 1，`|` 冻结世界，`$` 指定硬件、`&` 指定 CPU，`,` 预热 10 帧后正式测量 60 帧。原有 `=` 仍测 120 帧，`+` 仍测 10800 帧。

自动入口：`scripts/measure_simple_barrage.py --out <目录> --stage limit`，随后 `--stage pair --n 383`。首次从大厅运行可用 `--stage scan --enter`；禁止在性能窗口内 JTAG 读写或抓图。原始 UART 字段为八位十六进制，一次记录分多行输出。

## 截图与证据

`max383_hw_cpu.png` 是板上真实前台显存的无改动 RGB 图；`max383_hw_cpu_3x.png` 仅最近邻三倍放大。HUD 的 HWx100=5999 是截断值，实际接近 60 FPS；SWx100=42 是实际约 0.4225 FPS 的截断值。顶部 MAX60 是自动扫描缓存，手动固定场景细测不会回写它，正式上限以本报告的原始窗口数据为准。

应用 SHA256：`{summary['application_sha256']}`，完整 DDR 回读一致。

位流 SHA256：`{summary['bitstream_sha256']}`，沿用原位流、未重新综合、未写 Flash。本轮结果与此前全技能幸存者战斗截图以及旧验收数据分别保存。发布仅限 `feature/competition-demo-640x480` 的独立目录 `docs/benchmarks/20261025/simple-barrage-60frames/`，禁止更新 main；远端提交及文件核对结果见单独的 cloud_verification.json。
'''
    (OUT / 'README.md').write_text(report, encoding='utf-8', newline='\n')
    files = sorted(p for p in OUT.rglob('*') if p.is_file() and p.suffix != '.zip' and p.name != 'SHA256SUMS.txt')
    (OUT / 'SHA256SUMS.txt').write_text(''.join(hashlib.sha256(p.read_bytes()).hexdigest() + '  ' + p.relative_to(OUT).as_posix() + '\n' for p in files), encoding='utf-8')
    with zipfile.ZipFile(OUT / 'simple_barrage_evidence.zip', 'w', zipfile.ZIP_DEFLATED) as archive:
        for p in files + [OUT / 'SHA256SUMS.txt']:
            archive.write(p, p.relative_to(OUT).as_posix())
    with zipfile.ZipFile(OUT / 'simple_barrage_evidence.zip') as archive:
        assert archive.testzip() is None
        for line in archive.read('SHA256SUMS.txt').decode().splitlines():
            digest, name = line.split('  ', 1)
            assert hashlib.sha256(archive.read(name)).hexdigest() == digest
    print(json.dumps(summary, ensure_ascii=False, indent=2))


if __name__ == '__main__':
    main()
