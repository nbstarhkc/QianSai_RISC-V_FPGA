"""Bake a foot-anchored soft ground shadow into one small cached texture.

This intentionally improves on the source's constant-colour tight-mesh pass.
Blur and contact occlusion are offline; no extra FPGA pass is required.
"""
import math
import numpy as np
from PIL import Image, ImageFilter


def ground_shadow(sprite, world=None):
    w, h = sprite.size
    dw, dh, cx, cy = world or (w, h, 0, 0)
    alpha = sprite.getchannel('A')
    solid = alpha.point(lambda a: 255 if a > 24 else 0)
    left, top, right, bottom = solid.getbbox()
    foot = cy + (bottom - h / 2 - .5) * dh / h
    centre = cx + ((left + right) / 2 - w / 2) * dw / w
    body_height = (bottom - top) * dh / h
    body_width = (right - left) * dw / w
    slope_x, slope_y = .18, .18  # Common down/right light projection.
    x0 = cx + (left - w / 2) * dw / w - 3
    x1 = cx + (right - w / 2) * dw / w + body_height * slope_x + 3
    y0, y1 = foot - 3, foot + body_height * slope_y + 3
    width, height = x1 - x0, y1 - y0
    tw, th = min(64, math.ceil(width)), min(16, math.ceil(height))
    ss = 4
    dx, dy = width / (tw * ss), height / (th * ss)
    inv_y = -h / (dh * slope_y)
    source_y0 = bottom - .5 + (y0 - foot) * inv_y
    projection = alpha.transform((tw * ss, th * ss), Image.Transform.AFFINE,
        (dx * w / dw, -slope_x / slope_y * dy * w / dw,
         (x0 - cx - slope_x / slope_y * (y0 - foot)) * w / dw + w / 2,
         0, inv_y * dy, source_y0), Image.Resampling.BICUBIC)
    projection = projection.filter(ImageFilter.GaussianBlur(.85 / dx))
    projected = np.asarray(projection, dtype=np.float32) / 255 * .27
    yy, xx = np.mgrid[:th * ss, :tw * ss]
    xx = x0 + (xx + .5) * dx
    yy = y0 + (yy + .5) * dy
    # Compact darker contact under the body, with transparent padded edges.
    contact = .43 * np.exp(-2 * (((xx - centre) / max(2, body_width * .30)) ** 2
                                  + ((yy - foot) / 1.5) ** 2))
    opacity = 1 - (1 - projected) * (1 - contact)
    opacity[[0, -1], :] = 0
    opacity[:, [0, -1]] = 0
    mask = Image.fromarray(np.round(opacity * 255).astype('uint8')).resize(
        (tw, th), Image.Resampling.LANCZOS)
    mask = mask.point(lambda a: 0 if a < 3 else a)
    result = Image.new('RGBA', (tw, th), 'white')
    result.putalpha(mask)
    assert tw * th <= 1024  # Keep the large cache slot for player frames.
    return result, (width, height, (x0 + x1) / 2, (y0 + y1) / 2)
