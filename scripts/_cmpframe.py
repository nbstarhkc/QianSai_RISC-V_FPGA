"""Compare complete 640x360 BGRA captures; reject previews and truncated files."""
import argparse
from pathlib import Path


def compare(first, second):
    frames = []
    for path in (first, second):
        if path.suffix.lower() != '.bgra':
            raise ValueError(f'{path}: expected a raw .bgra capture')
        data = path.read_bytes()
        if len(data) != 640 * 360 * 4:
            raise ValueError(f'{path}: expected 921600 bytes, got {len(data)}')
        frames.append(data)
    hud = world = 0
    examples = []
    for offset in range(0, len(frames[0]), 4):
        a, b = (frame[offset:offset+4] for frame in frames)
        if a == b:
            continue
        x, y = (offset // 4) % 640, (offset // 4) // 640
        if y < 44:
            hud += 1
        else:
            world += 1
        if len(examples) < 20:
            examples.append((x, y, a.hex(), b.hex()))
    return hud, world, examples


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('first', type=Path)
    parser.add_argument('second', type=Path)
    parser.add_argument('--world-only', action='store_true', help='allow HUD FPS glyph differences')
    args = parser.parse_args()
    try:
        hud, world, examples = compare(args.first, args.second)
    except (OSError, ValueError) as error:
        parser.error(str(error))
    print('total diff pixels', hud + world, ' HUD(y<44)', hud, ' WORLD(y>=44)', world)
    for example in examples:
        print(example)
    raise SystemExit(int(bool(world or (hud and not args.world_only))))
