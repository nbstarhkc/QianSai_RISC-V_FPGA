"""repack_kit.py — rebuild firmware/kit/*.bin from the replaced art/kit PNGs.

The art/kit PNGs are bake intermediates; the game consumes firmware/kit/
{atlas,player_frames,effects,ground}.bin. After swapping the PNGs (epic
restyle), this script repacks all four bins in place:

  1. atlas.bin   <- root sprite cells, packed at the manifest offsets
                    (16-byte aligned, BGRA); crops recomputed from new alpha
                    bboxes and patched into manifest.json + firmware/kit/data.c.
  2. player_frames.bin <- animation/<Hero>_NN.png, 48 frames 64x64 BGRA.
  3. ground.bin + kit scene_assets.h <- ground/grassland.png quantized to a
                    fresh palette (runtime expands indices via the palette).
  4. effects.bin + effects.c <- skill fx / SlowBuff from the NEW art with the
                    OLD world geometry (from the previous bake), enemy death
                    18-frame noise dissolve + shadows regenerated from the NEW
                    monster art with the original algorithm (Unity noise mask,
                    kit_shadows.ground_shadow), prop death/shadow likewise,
                    player shadows recomputed. Record order preserved so the
                    kit_skill_visuals / kit_enemy_visuals / KIT_* indices stay
                    valid; those behavioural tables are carried over verbatim.

Run: python scripts/repack_kit.py
Needs Pillow, numpy, PyYAML. Original source archive must be at the repo root
(survivors-roguelike-kit-1.7.zip) for the dissolve-noise/material extraction.
"""
import io
import json
import re
import sys
from pathlib import Path

import numpy as np
import yaml
from PIL import Image, ImageOps

ROOT = Path(__file__).resolve().parent.parent
ART = ROOT / 'art/kit'
FW = ROOT / 'firmware' / 'kit'
BS = chr(92)   # backslash: regex patterns must survive text tooling intact
NL = chr(10)
sys.path.insert(0, str(Path(__file__).resolve().parent))
from kit_shadows import ground_shadow


def rgba(v):
    return tuple(round(min(1, max(0, v[c])) * 255) for c in 'rgba')


# ------------------------------------------------------- 0. wave variety patch
# 28 enemy types but the original wave tables spawn only 20 of them (5 types
# never spawn anywhere, 3 more only in the 12-minute-late endless mode) and
# each wave is single-species. Mix the missing types into theme-fitting waves
# as low-weight secondaries so normal play shows the whole roster.
# Idempotent: entries are skipped when already present. Rerunning export_kit.py
# resets manifest/data.c -- rerun this (repack_kit.py does it automatically).
WAVE_MIX = {
    # enemy index -> [(wave index, weight)]
    0:  [(0, 30), (9, 30)],    # CherryMonster  -> Slime / BoyFairy
    1:  [(2, 30), (24, 30)],   # ClockMonster   -> Gear / Gear1
    2:  [(7, 30), (21, 30)],   # CompassMonster -> EyeBall / EyeBall1
    3:  [(4, 30), (26, 30)],   # GarbageMonster -> Bat1 / Slime1
    24: [(5, 30), (17, 30)],   # PencilMonster  -> FlySkull / CrystalHealerFairy
    25: [(3, 30), (23, 30)],   # RockMonster    -> Bat / ForestGuardianFairy1
    26: [(22, 30), (25, 30)],  # SkullMonster   -> FlySkull1 / PinkFairy
    27: [(13, 30), (20, 30)],  # WoodMonster    -> ForestGuardianFairy / BoyFairy4
}


def patch_waves():
    manifest_path = ART / 'manifest.json'
    manifest = json.loads(manifest_path.read_text(encoding='utf-8'))
    waves = manifest['waves']
    changed = False
    for enemy, targets in WAVE_MIX.items():
        for wi, weight in targets:
            w = waves[wi]
            if any(e[0] == enemy for e in w['entries']):
                continue
            if len(w['entries']) >= 4:
                raise SystemExit('wave %d entries full, cannot mix enemy %d' % (wi, enemy))
            w['entries'].append([enemy, weight])
            changed = True
    if changed:
        manifest_path.write_text(
            json.dumps(manifest, ensure_ascii=False, indent=2) + '\n', encoding='utf-8')
    rows = ''.join(
        '{' + ','.join(str(w[k]) for k in ('start', 'end', 'rate', 'count', 'radius', 'pattern'))
        + ',%d,%d,' % (len(w['entries']), len(w['curve']))
        + '{' + ','.join('{' + ','.join(map(str, e)) + '}' for e in w['entries']) + '},'
        + '{' + ','.join('{' + ','.join(map(str, c)) + '}' for c in w['curve']) + '}},\n'
        for w in waves)
    c = (FW / 'data.c').read_text(encoding='utf-8')
    pat = '(const KitWave kit_waves' + BS + '[' + BS + ']=' + BS + '{' + BS + 'n).*?(' + BS + 'n' + BS + '};)'
    if not re.search(pat, c, flags=re.S):
        raise SystemExit('data.c kit_waves anchor not found')
    c = re.sub(pat, lambda m: m.group(1) + rows.rstrip(NL) + m.group(2), c, count=1, flags=re.S)
    (FW / 'data.c').write_text(c, encoding='utf-8')
    print('[waves] mixed %d missing enemy types into %d waves (manifest+data.c)'
          % (len(WAVE_MIX), sum(len(v) for v in WAVE_MIX.values())))


# ---------------------------------------------------------------- 1. atlas
def repack_atlas():
    manifest = json.loads((ART / 'manifest.json').read_text(encoding='utf-8'))
    sprites = sorted(manifest['sprites'], key=lambda s: s['id'])
    pixels = bytearray()
    for sp in sprites:
        im = Image.open(ART / sp['preview']).convert('RGBA')
        if im.size != (sp['width'], sp['height']):
            raise SystemExit('size mismatch %s: %s != %dx%d' % (
                sp['preview'], im.size, sp['width'], sp['height']))
        while len(pixels) % 16:
            pixels.append(0)
        if len(pixels) != sp['offset']:
            raise SystemExit('offset drift %s: packed %d != manifest %d' % (
                sp['preview'], len(pixels), sp['offset']))
        pixels.extend(im.tobytes('raw', 'BGRA'))
        box = im.getchannel('A').getbbox() or (0, 0, 0, 0)
        sp['crop'] = [box[0], box[1], box[2] - box[0], box[3] - box[1]]
    if len(pixels) > 0xe0000:
        raise SystemExit('atlas exceeds reserved DMA window')
    (FW / 'atlas.bin').write_bytes(pixels)
    (ART / 'manifest.json').write_text(
        json.dumps(manifest, ensure_ascii=False, indent=2) + '\n', encoding='utf-8')
    rows = ''.join('{%d,%d,%d,%s},\n' % (
        s['offset'], s['width'], s['height'], ','.join(map(str, s['crop'])))
        for s in sprites)
    c = (FW / 'data.c').read_text(encoding='utf-8')
    pat = '(const KitSprite kit_sprites' + BS + '[' + BS + ']=' + BS + '{' + BS + 'n).*?(' + BS + 'n' + BS + '};)'
    if not re.search(pat, c, flags=re.S):
        raise SystemExit('data.c kit_sprites anchor not found')
    c2 = re.sub(pat, lambda m: m.group(1) + rows.rstrip(NL) + m.group(2), c,
                count=1, flags=re.S)
    (FW / 'data.c').write_text(c2, encoding='utf-8')
    print('[atlas] %d cells, %d bytes, crops patched into manifest+data.c'
          % (len(sprites), len(pixels)))


# ------------------------------------------------------------ 2. player bins
def repack_player():
    data = bytearray()
    for who in ('Fighter', 'Assassin', 'Mage'):
        for i in range(16):
            im = Image.open(ART / 'animation' / ('%s_%02d.png' % (who, i))).convert('RGBA')
            if im.size != (64, 64):
                raise SystemExit('anim frame size %s %s' % (who, im.size))
            data.extend(im.tobytes('raw', 'BGRA'))
    if len(data) != 48 * 16384:
        raise SystemExit('player_frames size %d' % len(data))
    (FW / 'player_frames.bin').write_bytes(data)
    print('[player] 48 frames, %d bytes' % len(data))
    return data


# --------------------------------------------------------------- 3. ground
def repack_ground():
    im = Image.open(ART / 'ground' / 'grassland.png').convert('RGB')
    if im.size != (256, 256):
        raise SystemExit('grassland size %s' % (im.size,))
    q = im.quantize(colors=255, method=Image.MEDIANCUT)
    pal = q.getpalette()
    idx = q.tobytes()
    if len(idx) != 65536:
        raise SystemExit('ground index bytes %d' % len(idx))
    (FW / 'ground.bin').write_bytes(idx)
    n = max(idx) + 1
    entries = ','.join('0xff%02x%02x%02xu' % (pal[3 * k], pal[3 * k + 1], pal[3 * k + 2])
                       for k in range(n))
    h = (FW / 'scene_assets.h').read_text(encoding='utf-8')
    if 'kit_ground_palette[]={' not in h:
        raise SystemExit('scene_assets.h palette anchor not found')
    h2 = re.sub(r'kit_ground_palette\[\]=\{.*?\}',
                'kit_ground_palette[]={' + entries + '}', h, count=1, flags=re.S)
    # v3b 宏观调制表：map_world.png（3200x3200 世界美术）按 32px 块取均值 →
    # 100x100 打包 uint16（[15:8]=gain 0..255→着色 0.72..1.0 暗化-only、
    # [7:0]=warm 128 中性→R/B 色偏 ±3%）。20KB，渲染端解码（render.c v3b）。
    import numpy as np
    mw = ART / 'ground' / 'map_world.png'
    if mw.exists():
        m = np.asarray(Image.open(mw).convert('RGB')
                       .resize((3200, 3200), Image.LANCZOS)).astype(np.float64)
        blocks = m.reshape(100, 32, 100, 32, 3).mean(axis=(1, 3))
        lum = blocks @ np.array([0.299, 0.587, 0.114])
        lo, hi = np.percentile(lum, 5), np.percentile(lum, 95)
        # 明→不着色(gs=255)、暗→深着色(gs=0)：亮区保持原砖亮度，对比度安全
        gs = np.clip((lum - lo) / max(float(hi - lo), 1e-6), 0.0, 1.0)
        gs = np.round(gs * 255.0).astype(np.int64)
        lmean = max(float(lum.mean()), 1e-6)
        rb = (blocks[:, :, 0] / np.maximum(blocks[:, :, 2], 1e-9))
        rb0 = float(blocks[:, :, 0].mean() / max(float(blocks[:, :, 2].mean()), 1e-9))
        warm = np.clip(np.round(128 + (rb / rb0 - 1.0) * 200), 0, 255).astype(np.int64)
        packed = (gs << 8) | warm
        macro = ('static const uint16_t kit_ground_macro[10000]={'
                 + ','.join(str(int(v)) + 'u' for v in packed.flatten()) + '};\n')
        # 幂等：先删旧宏观表（v3 tint/add 与 v3b 打包两种），再插到调色板后
        h2 = re.sub(r'static const uint32_t kit_ground_macro_(tint|add)\[10000\]=\{.*?\};\n',
                    '', h2, flags=re.S)
        h2 = re.sub(r'static const uint16_t kit_ground_macro\[10000\]=\{.*?\};\n',
                    '', h2, flags=re.S)
        h2 = h2.replace('kit_ground_palette[]={' + entries + '};',
                        'kit_ground_palette[]={' + entries + '};\n' + macro)
        print('[ground] macro v3b: 100x100 packed gain/warm from %s' % mw.name)
    (FW / 'scene_assets.h').write_text(h2, encoding='utf-8')
    print('[ground] %d-colour palette, 65536 indices' % n)


# -------------------------------------------------------------- 4. effects
def repack_effects():
    from export_kit import Exporter, ATTACKS
    ex = Exporter(ROOT.parent / 'survivors-roguelike-kit-1.7.zip')
    manifest = json.loads((ART / 'manifest.json').read_text(encoding='utf-8'))
    old_c = (FW / 'effects.c').read_text(encoding='utf-8')
    old_h = (FW / 'effects.h').read_text(encoding='utf-8')

    def parse_table(src, name, n):
        m = re.search(name + BS + '[' + BS + ']=' + BS + '{(.*?)' + BS + 'n' + BS + '};',
                      src, flags=re.S)
        if not m:
            raise SystemExit('effects.c %s missing' % name)
        return [list(map(int, re.findall(r'-?\d+', row)))
                for row in re.findall(r'\{([^}]*)\}', m.group(1))]

    old_visuals = parse_table(old_c, 'const KitVisualSprite kit_visual_sprites', None)
    old_skill_vis = parse_table(old_c, 'const KitSkillSkill kit_skill_visuals', None) \
        if False else parse_table(old_c, 'const KitSkillVisual kit_skill_visuals', None)
    old_enemy_vis = parse_table(old_c, 'const KitEnemyVisual kit_enemy_visuals', None)

    data = bytearray()
    records = []

    def append(im, name=None, world=None):
        offset = len(data)
        data.extend(im.tobytes('raw', 'BGRA'))
        w, h = im.size
        dw, dh, cx, cy = world or (w, h, 0, 0)
        box = im.getchannel('A').getbbox() or (0, 0, 0, 0)
        crop = box[0] | box[1] << 8 | (box[2] - box[0]) << 16 | (box[3] - box[1]) << 24
        records.append((offset, w, h, round(dw * 256), round(dh * 256),
                        round(cx * 256), round(cy * 256), crop))
        return len(records) - 1

    # Unity sprite resolution (noise-mask alignment for the dissolve)
    import export_kit as ek

    def unity_sprite(ref):
        if ref['guid'] == 'a86470a33a6bf42c4b3595704624658b' and ref['guid'] not in ex.guid:
            image = Image.new('RGBA', (64, 64))
            from PIL import ImageDraw
            ImageDraw.Draw(image).ellipse((1, 1, 62, 62), fill='white')
            return image, (.5, .5), 64
        path = ex.resolve(ref)
        image = Image.open(io.BytesIO(ex.z.read(path))).convert('RGBA')
        meta = yaml.safe_load(ex.z.read(path + '.meta'))['TextureImporter']
        s = meta
        if meta['spriteMode'] == 2 and ref['fileID'] != 21300000:
            s = next(v for v in meta['spriteSheet']['sprites'] if v['internalID'] == ref['fileID'])
            r = s['rect']
            x, y, w, h = [int(r[k]) for k in ('x', 'y', 'width', 'height')]
            image = image.crop((x, image.height - y - h, x + w, image.height - y))
        alignment = s.get('alignment', meta.get('alignment', 0))
        pivots = [(.5, .5), (0, 1), (.5, 1), (1, 1), (0, .5), (1, .5), (0, 0), (.5, 0), (1, 0)]
        pivot = pivots[alignment] if alignment < 9 else (
            s.get('pivot', meta.get('spritePivot'))['x'],
            s.get('pivot', meta.get('spritePivot'))['y'])
        return image, pivot, meta['spritePixelsToUnits']

    # 1) 9 skill fx: NEW art, OLD world geometry
    for i, name in enumerate(ATTACKS):
        im = Image.open(ART / 'effects' / (name + '.png')).convert('RGBA')
        o = old_visuals[i]
        if im.size != (o[1], o[2]):
            raise SystemExit('skill fx size %s %s != %dx%d' % (name, im.size, o[1], o[2]))
        append(im, name, (o[3] / 256, o[4] / 256, o[5] / 256, o[6] / 256))
    # 2) SlowBuff: NEW art, OLD geometry
    im = Image.open(ART / 'effects' / 'SlowBuff.png').convert('RGBA')
    o = old_visuals[9]
    append(im, 'SlowBuff', (o[3] / 256, o[4] / 256, o[5] / 256, o[6] / 256))
    # 3) white: forced pure 1x1 (shader input, must not be styled)
    white_id = append(Image.new('RGBA', (1, 1), (255, 255, 255, 255)), 'white')

    # 4) enemies: noise dissolve of the NEW monster art + projected shadow
    noise = Image.open(io.BytesIO(ex.z.read(
        ex.guid['6e75b6128bb492846857bf4a52a2d076']))).convert('RGB')
    for k, e in enumerate(manifest['enemies']):
        sp = manifest['sprites'][e['sprite']]
        im = Image.open(ART / sp['preview']).convert('RGBA')
        w, h = im.size
        docs = ex.docs(ex.prefix + e['source'])
        sr = next(d for d in docs if d['__kind__'] == 'SpriteRenderer')
        mat = ex.docs(ex.resolve(sr['m_Materials'][0]))[0]['m_SavedProperties']
        colors = {k2: v for item in mat['m_Colors'] for k2, v in item.items()}
        source, pivot, ppu = unity_sprite(sr['m_Sprite'])
        box = source.getchannel('A').getbbox()
        cropped = source.crop(box)
        scaled = ImageOps.contain(cropped, im.size, Image.Resampling.LANCZOS)
        original = Image.open(io.BytesIO(ex.z.read(ex.prefix + sp['source'])))
        nr = noise.resize(original.size, Image.Resampling.BILINEAR)
        rect = sp.get('rect')
        if rect:
            x, y, rw, rh = [int(rect[q2]) for q2 in ('x', 'y', 'width', 'height')]
            nr = nr.crop((x, original.height - y - rh, x + rw, original.height - y))
        nr = nr.crop(box).resize(scaled.size, Image.Resampling.BILINEAR).getchannel('R')
        mask = Image.new('L', im.size, 255)
        mask.paste(nr, ((w - scaled.width) // 2, h - scaled.height))
        values = np.asarray(mask) / 255
        px = np.asarray(im)
        first = len(records)
        for frame in range(18):
            cut = frame / 18
            arr = px.copy()
            arr[values < cut] = 0
            edge = (values >= cut) & (values < cut + .05)
            arr[edge, :3] = rgba(colors['_EdgeColor'])[:3]
            append(Image.fromarray(arr),
                   e['name'] + '_death_' + str(frame) if frame in (0, 8, 16) else None)
        shadow, shadow_world = ground_shadow(im)
        shadow_id = append(shadow, e['name'] + '_shadow', shadow_world)
        if old_enemy_vis[k][0] != first or old_enemy_vis[k][1] != shadow_id:
            raise SystemExit('record drift enemy %s: %d/%d != %d/%d' % (
                e['name'], first, shadow_id, old_enemy_vis[k][0], old_enemy_vis[k][1]))

    # 5) prop body + fallback + shadow
    im = Image.open(ART / 'effects' / 'Prop.png').convert('RGBA')
    o = old_visuals[543]
    prop_base = append(im, 'Prop', (o[3] / 256, o[4] / 256, o[5] / 256, o[6] / 256))
    o = old_visuals[544]
    append(Image.open(ART / 'effects' / 'PropShadowSourceFallback.png').convert('RGBA'),
           'PropShadowSourceFallback', (o[3] / 256, o[4] / 256, o[5] / 256, o[6] / 256))
    prop = Image.open(ART / 'effects' / 'Prop.png').convert('RGBA')
    o = old_visuals[543]
    shadow, shadow_world = ground_shadow(prop, (o[3] / 256, o[4] / 256, o[5] / 256, o[6] / 256))
    prop_shadow = append(shadow, 'PropShadow', shadow_world)

    # 6) prop death: noise dissolve of the NEW prop art
    prop_mat = ex.docs(ex.kit + 'Art/Matrials/Prop.mat')[0]['m_SavedProperties']
    ref = next(d['_NoiseTex']['m_Texture'] for d in prop_mat['m_TexEnvs'] if '_NoiseTex' in d)
    prop_noise = Image.open(io.BytesIO(ex.z.read(ex.resolve(ref)))).convert('RGB')
    dw, dh = prop.size
    values = np.asarray(prop_noise.resize((dw, dh), Image.Resampling.BILINEAR))[:, :, 0] / 255
    px = np.asarray(prop)
    prop_death = len(records)
    for frame in range(18):
        cut = frame / 18
        arr = px.copy()
        arr[values < cut] = 0
        arr[(values >= cut) & (values < cut + .05), :3] = 255
        append(Image.fromarray(arr))

    # 7) player shadows from the NEW frames
    player_raw = (FW / 'player_frames.bin').read_bytes()
    player_shadows = []
    for character in range(3):
        start = character * 16 * 16384
        im = Image.frombytes('RGBA', (64, 64), player_raw[start:start + 16384], 'raw', 'BGRA')
        shadow, shadow_world = ground_shadow(im, (64, 64, 0, -10))
        player_shadows.append(append(shadow, 'PlayerShadow' + str(character), shadow_world))

    # index-stability checks against the previous bake
    def hx(name):
        m = re.search('#define ' + name + ' (\\d+)u?', old_h)
        return int(m.group(1))
    assert prop_base == hx('KIT_PROP_BASE'), (prop_base, hx('KIT_PROP_BASE'))
    assert prop_shadow == hx('KIT_PROP_SHADOW')
    assert prop_death == hx('KIT_PROP_DEATH')

    (FW / 'effects.bin').write_bytes(data)
    rows = '\n'.join('{%s},' % ','.join(map(str, r)) for r in records)
    skill_rows = '\n'.join('{%s},' % ','.join(map(str, r)) for r in old_skill_vis)
    enemy_rows = '\n'.join('{%s},' % ','.join(map(str, r)) for r in old_enemy_vis)
    player_crops = []
    for f in range(48):
        im = Image.frombytes('RGBA', (64, 64), player_raw[f * 16384:(f + 1) * 16384], 'raw', 'BGRA')
        b = im.getchannel('A').getbbox()
        assert b
        player_crops.append(b[0] | b[1] << 8 | (b[2] - b[0]) << 16 | (b[3] - b[1]) << 24)
    c = '#include "effects.h"\n'
    c += 'const KitVisualSprite kit_visual_sprites[]={\n%s\n};\n' % rows
    c += 'const KitSkillVisual kit_skill_visuals[]={\n%s\n};\n' % skill_rows
    c += 'const KitEnemyVisual kit_enemy_visuals[]={\n%s\n};\n' % enemy_rows
    c += 'const uint32_t kit_player_crops[48]={%s};\n' % ','.join(map(str, player_crops))
    c += 'const uint16_t kit_player_shadows[3]={%s};\n' % ','.join(map(str, player_shadows))
    (FW / 'effects.c').write_text(c, encoding='utf-8')
    h = re.sub(r'#define KIT_EFFECT_BYTES \d+u',
               '#define KIT_EFFECT_BYTES %du' % len(data), old_h, count=1)
    (FW / 'effects.h').write_text(h, encoding='utf-8')
    print('[effects] %d records, %d bytes (order stable vs previous bake)'
          % (len(records), len(data)))


if __name__ == '__main__':
    patch_waves()
    repack_atlas()
    repack_player()
    repack_ground()
    repack_effects()
    print('repack done')
