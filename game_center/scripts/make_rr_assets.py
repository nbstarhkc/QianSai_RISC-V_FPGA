"""Pack verified branch resources using the firmware's fixed DEFLATE format."""
from pathlib import Path
import zlib

ROOT = Path(__file__).resolve().parents[2]
for name in ('atlas', 'barrage'):
    raw = (ROOT / f'game_center/assets/rrootage/{name}.bin').read_bytes()
    c = zlib.compressobj(9, zlib.DEFLATED, -15, 9, zlib.Z_FIXED)
    data = c.compress(raw) + c.flush()
    assert zlib.decompress(data, -15) == raw
    target = ROOT / f'game_center/assets/build/rr_{name}_z.bin'
    target.write_bytes(data)
    print(f'rRootage {name}: {len(raw)} -> {len(data)} bytes')
