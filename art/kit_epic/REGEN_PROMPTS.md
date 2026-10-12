# 史诗素材补跑提示词包（v2 — 修正版，给 AI 生成 agent）

> v1 的产出有两类问题，本包只覆盖**需要重生成的部分**：
> **A. 4 张生成彻底失败（纯黑单色）** + **B. 地面砖（重复感 + 上下接缝断裂）**
> 另附 v1 的两个教训修正（朝向、透明底），重生成任何其他素材时也要遵守。
>
> 参考图都在 `src_original/`（原 Q 版图，作结构/朝向/尺寸对位用）。
> 全局风格同 `PROMPTS.md` §1 的风格圣经（史诗暗黑像素风、左上光源、
> 宝石色系、暗色 1px 描边+内发光）。

---

## ⚠ 教训修正（v1 犯过的两个错，这次必须改）

1. **朝向**：不要在提示词里指定"facing left/right"！v1 给英雄写了
   "3/4 facing left"，结果与引擎翻转约定相反，全角色后撤步。正确写法：
   **"same orientation and pose as the reference image"**（以参考图朝向为准）。
2. **透明底**：v1 有 4 张输出了纯黑单色（等于整张画在黑底上）。提示词除
   "isolated on transparent background" 外，加一句
   **"PNG with alpha channel, background fully transparent (alpha=0),
   sprite pixels only"**；交付前必须程序化验 alpha（见 §QA）。

---

## A. 4 张失败件（逐张提示词）

尺寸是硬约束（游戏裁剪盒/图集绑死），文件名一字不改。生成建议按 8 倍栅格
（32×32→256×256，24×24→192×192，14×14→112×112）再最近邻缩小。

### A1. `049_ghost.png`（32×32，幽灵怪物）
```
EPIC DARK-FANTASY PIXEL ART. A spectral ghost monster, same orientation and
pose as the reference image (src_original/049_ghost.png): floating ghost with
tattered shroud, wailing expression, wispy trailing tail below. Epic villain
restyle: pale cyan-grey translucent body with deep indigo shadow folds,
glowing white-cyan eyes, cold spectral glow aura, few floating spirit wisps.
Bold silhouette readable at 32px. PNG with alpha channel, background fully
transparent (alpha=0), sprite pixels only, no black backdrop. 32x32 pixel
grid, chunky pixels, crisp edges without anti-aliasing.
```

### A2. `070_treasurebox.png`（24×24，宝箱道具）
```
EPIC DARK-FANTASY PIXEL ART. A golden treasure chest, same orientation as the
reference image (src_original/070_treasurebox.png): closed chest with iron
trim and lock. Epic loot aesthetic: ornate gold with warm rim light, glowing
seams of light escaping the lid, tiny spark highlights, bold silhouette
readable at 24px. PNG with alpha channel, background fully transparent
(alpha=0), sprite pixels only, no black backdrop. 24x24 pixel grid, chunky
pixels, crisp edges without anti-aliasing.
```

### A3. `007_insidescope_icon.png`（32×32，InsideScope 技能图标）
```
EPIC DARK-FANTASY PIXEL ART. Epic skill emblem medallion: dark forged-iron
round ring (keep the ring silhouette of the reference image
src_original/007_insidescope_icon.png), crimson inner-range aura glyph in the
center — concentric targeting scope with a glowing red core, runic glow etched
into the ring, faint energy wisps escaping the frame. Centered composition,
instantly readable at 32px. PNG with alpha channel, background fully
transparent (alpha=0), sprite pixels only, no black backdrop. 32x32 pixel
grid, chunky pixels, crisp edges without anti-aliasing.
```

### A4. `effects/CircularAttack.png`（14×14，环形火焰斩特效帧）
```
EPIC DARK-FANTASY PIXEL ART. In-game skill effect sprite: circular flame ring
sweep, same orientation as the reference image
(src_original/effects/CircularAttack.png) — a curved arc of orange-gold flame
with ember sparks, motion-blur streaks suggesting clockwise sweep. Strong
glow, dynamic energy, tiny sprite must read as a flame arc at 14x14. PNG with
alpha channel, background fully transparent (alpha=0), sprite pixels only,
no black backdrop. 14x14 pixel grid, crisp edges without anti-aliasing.
```

---

## B. 地面砖 `ground/grassland.png`（256×256，本包重点）

**问题数据（现版本实测）**：上下接缝跳变 30.6（自然行差 7.0 的 4.4 倍=
明显断裂）；左右接缝 1.16（横向环绕其实已做对）；6×4 次平铺下砖内大块
特征重复刺眼。**要求：四边真正环绕 + 反重复 + 压暗保可读**。

```
SEAMLESS TILEABLE EPIC DARK-FANTASY GRASSLAND TEXTURE, 256x256 pixels,
top-down pixel-art game ground tile.

HARD REQUIREMENTS:
- PERFECTLY SEAMLESS 4-EDGE WRAP: the image must tile seamlessly in BOTH
  axes — top edge row continues into bottom edge row, left edge column
  continues into right edge column. Verify by tiling 2x2: the seams must be
  invisible. (This is the #1 acceptance criterion.)
- ANTI-REPETITION: fine-grained organic texture only — small grass tufts,
  tiny pebbles, subtle soil grain, evenly distributed. NO large distinctive
  features, NO prominent flowers, NO recognizable motifs, NO visible periodic
  patterns — the tile repeats ~6x4 times over the map and any landmark makes
  the grid obvious. Variation should be multi-scale but every feature small
  and homogeneous in density.
- DARK RESTRAINED PALETTE for gameplay readability (bright attacks, pickups
  and heroes must pop against it): deep moss greens and dark soil tones,
  values in range RGB(30..120), average luminance below 90. Subtle cool
  indigo shadows in the grass depth, faint desaturated warm highlights on
  tuft tips (epic style, but restrained — this is background, not scenery).
- Style consistent with an epic dark-fantasy game set: painterly pixel
  texture, 4-6 color ramps per material, no anti-aliasing, crisp pixels,
  isolated as a pure texture (no vignette, no lighting gradient across the
  tile — lighting must be uniform so tiles meet invisibly).

Output: 256x256 PNG, RGB (opaque is fine — this is the ground layer).
```

**QA（必须过，不过就重生成）**：把生成图替换后跑下面三行——三项全绿才算数：
```python
import numpy as np; from PIL import Image
a = np.asarray(Image.open('art/kit/ground/grassland.png').convert('RGB')).astype(int)
print('v-seam', abs(a[0]-a[-1]).mean(), 'h-seam', abs(a[:,0]-a[:,-1]).mean(), 'lum', a.mean())
# 验收：v-seam < 8、h-seam < 8（自然行差约 7）、lum < 90
```
若 AI 达不到无缝，可用后期兜底：取生成图做**周期化混合**（把上下边、
左右边各 8px 做交叉渐变回绕），再跑上面的 QA。

---

## C. 交付与接入

1. 输出按原文件名放回 `art/kit/`（地面放 `art/kit/ground/grassland.png`）。
2. 跑 QA（§A 各图验 alpha：四角 alpha=0；§B 跑上面三行）。
3. 接入游戏（仓库根目录）：
   ```bash
   python scripts/repack_kit.py          # 重建四个 bin（死亡帧/阴影自动重新烘焙）
   python stream/scripts/build_firmware_soa.py   # 重编固件
   ```
   然后上板验证（朝向看角色、黑块看战场纯黑像素为 0、地面看平铺接缝）。
   确认后如需持久化再烧 Flash 应用区（`verify_flash_boot.py`）。

## D. 附：如果顺手想重生成英雄（可选，当前已用镜像修复朝向）

英雄（`024/026/028` 全身、`animation/*_00..15` 帧）当前是 v1 图水平镜像后
的状态，玩起来朝向已正确。若要重画，提示词里的朝向描述必须改成
**"same orientation and pose as the reference image"**，其余同 PROMPTS.md
§3A/§3C；尺寸 32×48（全身）、64×64（动画帧），动画帧 16 连脚底基线一致。

---

## E. 刺客重生成（v2 新增——正面像问题，必须 3/4 侧身）

**问题**：刺客 16 帧动画被画成完全正面对称（对称度 10~12，战士/法师 22~30），
水平镜像对对称图无效果 → 移动时永远正面朝玩家。**重生成要求 3/4 侧身
不对称姿态**。战士/法师正常，不用重画。

**数量**：18 张 — `026_assassin.png`（32×48）、`027_assassin_portrait.png`
（64×96）、`animation/Assassin_00.png ... Assassin_15.png`（64×64，16 帧）。

**姿态硬要求（每条提示词都要带）**：
```
CRITICAL POSE REQUIREMENT: 3/4 SIDE VIEW, body clearly angled with one
shoulder toward the viewer — NOT front-facing, NOT symmetric. The pose must
be visibly asymmetric: one dagger arm extended forward toward the viewer's
left, the other pulled back; legs in a staggered stance with one leading.
When the sprite is horizontally mirrored it must look clearly DIFFERENT
(asymmetry score > 15).
```

### E1. `026_assassin.png`（32×48 全身）
```
EPIC DARK-FANTASY PIXEL ART. Shadow assassin hero, full body, same
orientation as the reference image (src_original/026_assassin.png):
[CRITICAL POSE REQUIREMENT above]
twin glowing daggers held in an angled ready stance, dark hooded leather
armor with purple rune stitching, cyan ghost-flame wisps trailing behind,
tattered half-cape blowing to the trailing side (asymmetric silhouette).
Bold silhouette readable at 32px. PNG with alpha channel, background fully
transparent (alpha=0). 32x48 pixel grid, chunky pixels, crisp edges.
```

### E2. `027_assassin_portrait.png`（64×96 立绘）
```
EPIC DARK-FANTASY PIXEL ART. Close-up bust portrait of the same shadow
assassin design as E1 and the reference image (src_original/027_assassin_portrait.png):
[CRITICAL POSE REQUIREMENT — head and shoulders angled 3/4, NOT frontal]
glowing cyan eyes visible under the hood at an angle, one dagger raised
near the face, dramatic rim light from upper-left. PNG with alpha channel,
background fully transparent (alpha=0). 64x96 pixel grid, crisp edges.
```

### E3. `animation/Assassin_00..15.png`（64×64，16 帧序列）
```
EPIC DARK-FANTASY PIXEL ART. Same assassin design as E1, same orientation as
the reference frames (src_original/animation/Assassin_NN.png):
[CRITICAL POSE REQUIREMENT — every frame 3/4 angled, never frontal]
Sequence NN/16: frames 00-07 = idle breathing loop (weight on back leg,
blades held at angled guard, subtle torso sway); frames 08-15 = running
cycle (3/4 angled stride, leading leg toward viewer's left, trailing cape
and hood tassels lagging behind = asymmetric in every frame).
Character centered, feet baseline identical across all 16 frames, costume
and colours pixel-identical between frames. PNG with alpha channel,
background fully transparent (alpha=0). 64x64 pixel grid, crisp edges.
```

**QA（交付前自查）**：对每张跑对称度——
```python
import numpy as np; from PIL import Image, ImageOps
im = Image.open(path).convert('RGBA')
score = np.abs(np.asarray(im).astype(float) - np.asarray(ImageOps.mirror(im)).astype(float)).mean()
print(path, score)   # 验收：score > 15（低于 15 = 仍是正面像，重画）
```
镜像后与原图目视必须"明显不同"。接入：放回 `art/kit/` 同名位置 →
`python scripts/repack_kit.py` → `python stream/scripts/build_firmware_soa.py`。

---

## F. 整张大地图生成（v3 —— 大图分解方案，解决 256 平铺方块感）

**背景**：地图实际 3200×3200 像素（100×100 块）。256×256 地面砖在整图上平铺
~12×12 次，砖内图案节奏照出网格。整图直接当纹理装不下（41MB vs 256KB 显存
窗口）——正确做法是**大图分解**：你生成一张 3200×3200 整图，我提取
"大尺度明暗/色相变化"做成 50×50 宏观调制表（2.5KB），渲染时每 64×64 像素
块按表给乘色调；细纹理仍来自 256 砖。方块感由大图的地貌变化打散。

### F1. `map_world.png`（3200×3200，整图，唯一一张）

```
EPIC DARK-FANTASY PIXEL ART. Top-down 2D game world ground map, 3200x3200
pixels, shown as ONE complete image (finite world, does NOT need to tile or
wrap at edges). A vast dark teal-green grassland seen from above, in the same
style as the reference ground texture (src_original/ground/grassland.png) but
at world scale:

- LARGE-SCALE TERRAIN VARIATION is the whole point: broad regions of lighter
  moss and darker hollows, gentle sunlit clearings vs shaded depressions,
  subtle dry patches and lusher areas, faint winding wear-trails of lighter
  soil — like natural meadow/steppe macro texture seen from a drone. These
  regions must be ORGANIC and IRREGULAR, sizes from ~100 to ~800 pixels,
  no repeating pattern anywhere.
- Fine detail only as texture grain: short grass, tiny pebbles, soil grain —
  small and homogeneous, no recognizable individual objects.
- NO objects: no rocks, no trees, no flowers, no buildings, no creatures, no
  water pools — obstacles are drawn by the engine separately. Pure ground.
- DARK RESTRAINED PALETTE for gameplay readability: deep moss green and dark
  teal, values RGB(30..120), average luminance below 90, subtle cool indigo
  in the hollows, faint desaturated warm tint in the sunlit patches.
- Uniform lighting: no vignette, no global gradient, no shadows of unseen
  objects — the light is even across the whole map (local variation comes
  from the terrain shading itself).
```

**QA**：尺寸 3200×3200；平均亮度 <90；目视 3×3 缩览应像"一张真实的地貌图"
（大块疏密变化清晰）而不是平铺纹理。**不需要无缝**（有限世界）。

### F2.（备选，零引擎改动）细节砖去地标版 `ground/grassland.png`（256×256）

若暂不想做大图方案，只求快速改善：
```
SEAMLESS TILEABLE GROUND TEXTURE, 256x256, top-down pixel-art grassland,
same style/palette as F1. PURE HOMOGENOUS FINE GRAIN — uniform short grass
and soil grain like fine gravel or static noise, evenly distributed at all
scales. ABSOLUTELY NO motifs: no tuft clusters, no plants, no flowers, no
pebbles larger than 2px, no recognizable shapes anywhere — variation only
in micro texture. PERFECT 4-EDGE WRAP (top matches bottom, left matches
right). Dark restrained greens, average luminance below 90. No anti-aliasing.
```
QA 同 PROMPTS.md §B 三行脚本（v-seam<8、h-seam<8、lum<90）。

### 交付

F1 交付后把大图给我：我提宏观调制表 + 改地面渲染（每 64 块乘色）+
板测验证帧预算，然后 repack/固件/Flash 一条龙。F2 则直接走老流程
（repack_kit.py → build_firmware_soa.py）。
