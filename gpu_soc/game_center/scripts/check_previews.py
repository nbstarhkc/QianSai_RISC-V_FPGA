"""Host-side check for the launcher preview fixtures, no board needed.

Re-encodes every capture exactly like make_previews.py does and then decodes the
result with a Python mirror of the firmware's inflate (stored and fixed-Huffman
blocks only). That proves three things at once:

  * the palettes and index planes survive the deflate round trip,
  * the stream never contains a dynamic Huffman block, which the firmware
    decoder deliberately does not implement, and
  * the firmware's decoding algorithm reproduces the source indices bit for bit
    (so the hub cannot show a garbled preview because of a decoder bug).

    python game_center/scripts/check_previews.py
"""
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import make_previews as mp  # noqa: E402

LEN_BASE = [3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59,
            67, 83, 99, 115, 131, 163, 195, 227, 258]
LEN_EXTRA = [0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3,
             4, 4, 4, 4, 5, 5, 5, 5, 0]
DIST_BASE = [1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385,
             513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577]
DIST_EXTRA = [0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8,
              9, 9, 10, 10, 11, 11, 12, 12, 13, 13]


class Bits:
    def __init__(self, data):
        self.d = data
        self.p = 0
        self.buf = 0
        self.cnt = 0

    def bit(self):
        if not self.cnt:
            self.cnt = 8
            self.buf = self.d[self.p] if self.p < len(self.d) else 0
            self.p += 1
        b = self.buf & 1
        self.buf >>= 1
        self.cnt -= 1
        return b

    def bits(self, n):
        v = 0
        for i in range(n):
            v |= self.bit() << i
        return v

    def code(self, n):
        """Huffman codes are packed MSB first, unlike integer fields."""
        v = 0
        for _ in range(n):
            v = (v << 1) | self.bit()
        return v

    def align(self):
        drop = self.cnt & 7
        self.buf >>= drop
        self.cnt -= drop
        whole = self.cnt >> 3
        self.p -= whole
        self.cnt = 0
        self.buf = 0


def table(lens):
    count = [0] * 16
    for l in lens:
        count[l] += 1
    count[0] = 0
    offs = [0] * 16
    for l in range(1, 16):
        offs[l] = offs[l - 1] + count[l - 1]
    symbol = [0] * len(lens)
    for i, l in enumerate(lens):
        if l:
            symbol[offs[l]] = i
            offs[l] += 1
    return count, symbol


def decode_symbol(z, count, symbol):
    code = first = index = 0
    for length in range(1, 16):
        code |= z.bit()
        cnt = count[length]
        if code - first < cnt:
            return symbol[index + (code - first)]
        index += cnt
        first = (first + cnt) << 1
        code <<= 1
    return -1


def inflate(data, limit):
    """Fixed/stored-only inflate, mirroring firmware/game_center/hub.c."""
    lens = [8] * 144 + [9] * 112 + [7] * 24 + [8] * 8
    count, symbol = table(lens)
    z = Bits(data)
    out = bytearray()
    while True:
        last = z.bits(1)
        btype = z.bits(2)
        if btype == 1:
            while True:
                s = decode_symbol(z, count, symbol)
                if s < 0:
                    raise ValueError('bad symbol')
                if s < 256:
                    out.append(s)
                elif s == 256:
                    break
                else:
                    i = s - 257
                    if i >= 29:
                        raise ValueError('bad length code')
                    length = LEN_BASE[i] + z.bits(LEN_EXTRA[i])
                    ds = z.code(5)
                    if ds >= 30:
                        raise ValueError('bad distance code')
                    dist = DIST_BASE[ds] + z.bits(DIST_EXTRA[ds])
                    if dist > len(out):
                        raise ValueError('distance past the start of the output')
                    for _ in range(length):
                        out.append(out[-dist])
        elif btype == 0:
            z.align()
            ln = z.d[z.p] | (z.d[z.p + 1] << 8)
            nl = z.d[z.p + 2] | (z.d[z.p + 3] << 8)
            z.p += 4
            if ln ^ nl != 0xFFFF:
                raise ValueError('bad stored length')
            out += z.d[z.p:z.p + ln]
            z.p += ln
        else:
            raise ValueError('dynamic Huffman block: the firmware decoder cannot read it')
        if last:
            break
        if len(out) > limit:
            raise ValueError('output overrun')
    return bytes(out)


def main():
    bad = 0
    for name in mp.ORDER:
        blob, _ = mp.encode(mp.SRC / (name + '.bmp'))
        im = mp.Image.open(mp.SRC / (name + '.bmp')).convert('RGB')
        indices = im.resize((mp.W, mp.H), mp.Image.BOX).quantize(
            colors=256, method=mp.Image.MEDIANCUT, dither=mp.Image.NONE).tobytes()
        try:
            out = inflate(blob, len(indices) + 16)
            ok = out == indices
        except ValueError as exc:
            out, ok = b'', False
            print('%-6s decoder error: %s' % (name, exc))
        print('%-6s %6d B compressed -> %6d B, %s'
              % (name, len(blob), len(out), 'OK' if ok else 'MISMATCH'))
        bad += 0 if ok else 1
    if bad:
        raise SystemExit('%d preview(s) failed' % bad)
    print('all %d previews decode exactly; run the firmware build to embed them'
          % len(mp.ORDER))


if __name__ == '__main__':
    main()
