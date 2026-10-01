"""Analyze PER1 external DMA/HDMI port counters (CPU internal DDR traffic excluded)."""
import argparse
import json
import re
import statistics
from pathlib import Path

EVENTS = [
    'engine_busy', 'affine_sample', 'texture_load', 'narrow_read_wait',
    'narrow_read_beats', 'narrow_ar_wait', 'narrow_write_stall', 'narrow_write_beats',
    'engine_b_wait', 'narrow_aw_wait', 'producer_buffer_wait', 'sample_pixels',
    'narrow_read_requests', 'narrow_write_requests', 'queue_active', 'queue_setup',
    'shared_read_beats', 'video_read_beats', 'dma_read_beats', 'dma_ar_wait',
    'soc_ar_wait', 'shared_read_gap', 'shared_read_backpressure', 'wide_write_requests',
    'wide_write_beats', 'wide_write_stall', 'wide_write_feed_gap', 'wide_response_wait',
    'shared_read_requests', 'video_ar_wait', 'wide_aw_wait', 'wide_responses',
]

def analyze(path, skip=1, frozen=True):
    samples = []
    for block in path.read_text(encoding='utf8').split('HW fps=')[1:]:
        s = {k: int(v, 16) for k, v in re.findall(r'([a-z][a-z0-9_]*)=([0-9a-f]{8})', 'fps='+block)}
        if not all(k in s for k in ['cpu', 'perf_ticks'] + [f'p{i:02x}' for i in range(32)]):
            continue
        if s.get('underflow') or s.get('axi_errors'):
            raise ValueError('Video/AXI errors in '+str(path))
        samples.append(s)
    samples = samples[skip:]
    if len(samples) < 4:
        raise ValueError('At least four complete stable reports required')
    if frozen and any(s.get('game_frame') != 10000 or s.get('enemies') != 384 or
                      s.get('affine_uncached') or s.get('triple_buffer') != 1 for s in samples):
        raise ValueError('Expected frozen 384 enemies, texture cache and triple buffering')
    elapsed = sum(s['perf_ticks'] for s in samples)
    counts = [sum(s[f'p{i:02x}'] for s in samples) for i in range(32)]
    result = {'log': str(path), 'reports': len(samples), 'skipped_complete_reports': skip,
              'fps': 3600*len(samples)/sum(s['sc_delta'] for s in samples),
              'measured_seconds': elapsed/1e8,
              'external_MBps': {name: counts[i]*16*100/elapsed for name,i in
                                [('read',16),('video_read',17),('dma_read',18),('write',24)]},
              'events': {name: {'percent_cycles': counts[i]*100/elapsed,
                                'per_frame': counts[i]/(60*len(samples))}
                         for i,name in enumerate(EVENTS)},
              'limits': 'Events overlap; not a partition. External DMA/HDMI port only, excluding internal CPU DDR traffic. Counter window excludes report formatting.'}
    for key in ('peak','eng','sim_ticks','world_ticks','hud_ticks','flush_ticks','wait_ticks','trail_ticks'):
        result[key] = statistics.mean(s[key] for s in samples)
    result['wide_read_beats_per_request'] = counts[16]/max(1,counts[28])
    result['wide_write_beats_per_request'] = counts[24]/max(1,counts[23])
    result['engine_b_wait_cycles_per_write'] = counts[8]/max(1,counts[13])
    return result

if __name__ == '__main__':
    ap=argparse.ArgumentParser(description=__doc__)
    ap.add_argument('log',type=Path)
    ap.add_argument('--out',type=Path,required=True)
    ap.add_argument('--skip',type=int,default=1)
    ap.add_argument('--game',action='store_true')
    args=ap.parse_args()
    result=analyze(args.log,args.skip,not args.game)
    args.out.write_text(json.dumps(result,indent=2)+'\n',encoding='utf8')
    print(json.dumps(result,indent=2))
