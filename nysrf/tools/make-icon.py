#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""把用户给的 N+Y 笔锋山水版 logo 做成输入法要用的图标。

源图：2048x2048 JPEG，米白宣纸底 + 墨黑笔锋 + 青绿山水渐变。

处理：
  1. **去纸底**：按"与纸底颜色的距离"算 alpha —— 纸色附近透明，墨与青绿保留原色。
     不用"亮度取反"是因为那样会把青绿山水（中亮度）也弄成半透明，颜色会脏。
  2. **紧致裁剪**：按 alpha 的包围盒裁掉四周空白，再留一点点边距（图标里字要占满）。
  3. **多尺寸导出**：256/128/64/48/32/24/16 打进一个 .ico。
     16/32 这种小尺寸下细笔锋会糊，所以额外导出一组"加粗版"（对 alpha 做一次
     膨胀 + 提对比），专供小尺寸用。
  4. 另存 1024 PNG（README / 宣传用）。

输出到 assets/icons/。
"""
import os
import sys

from PIL import Image, ImageFilter

SRC = sys.argv[1] if len(sys.argv) > 1 else None
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT = os.path.join(ROOT, 'assets', 'icons')


def paper_alpha(img, keep_dark=118.0, paper_lum=212.0, paper_sat=26.0, color_sat=40.0):
    """把宣纸底变透明，保留墨色与青绿山水。

    第一版按"到四角纸色的距离"判定，结果**纸底纹理**让整张图都判成了前景（裁剪尺寸
    仍是 2048x2048），因为角落取色代表不了整张纸的亮度起伏。

    改成按**亮度 + 饱和度**判定，稳定得多：
      * 墨/深色：亮度低 -> 全不透明，颜色原样保留；
      * 青绿山水：饱和度高 -> 全不透明；
      * 宣纸：又亮又不饱和 -> 全透明；
      * 其余在两者之间线性过渡，边缘不硬。
    """
    img = img.convert('RGBA')
    w, h = img.size
    px = img.load()
    for y in range(h):
        for x in range(w):
            r, g, b, a = px[x, y]
            lum = 0.299 * r + 0.587 * g + 0.114 * b
            sat = max(r, g, b) - min(r, g, b)
            if lum <= keep_dark:
                na = 255                       # 墨
            elif sat >= color_sat:
                na = 255                       # 青绿等有彩色
            elif lum >= paper_lum and sat <= paper_sat:
                na = 0                         # 宣纸
            else:
                # 介于墨与纸之间：按亮度线性，再按饱和度补偿一点
                t = (paper_lum - lum) / max(1.0, paper_lum - keep_dark)
                t = min(1.0, max(0.0, t + sat / 255.0 * 0.5))
                na = int(255 * t)
            px[x, y] = (r, g, b, min(a, na))
    return img


def tight_crop(img, pad_ratio=0.05, alpha_floor=36):
    """按"明显不透明"的像素求包围盒再裁。

    直接 getbbox() 会把边缘噪声也算成内容 —— 实测裁完仍是 2048x2048（图案只占一半，
    做成小图标就太小）。原因有两层：
      1) alpha 里到处是**孤立噪点**（JPEG 压缩让纸底局部饱和度超标，被判成前景）；
      2) 所以先对 alpha 做**中值滤波**去掉孤立点，再按阈值二值化求包围盒。
    """
    a = img.split()[-1].filter(ImageFilter.MedianFilter(5))
    img.putalpha(a)
    a = a.point(lambda v: 255 if v > alpha_floor else 0)
    bbox = a.getbbox()
    if not bbox:
        return img
    l, t, r, b = bbox
    w, h = img.size
    # 让裁出来的区域是正方形（图标要求），并留边距
    cx, cy = (l + r) / 2, (t + b) / 2
    side = max(r - l, b - t) * (1 + pad_ratio * 2)
    half = side / 2
    l = max(0, int(cx - half)); t = max(0, int(cy - half))
    r = min(w, int(cx + half)); b = min(h, int(cy + half))
    return img.crop((l, t, r, b))


def thicken_small(img, radius=3):
    """给 16/32 px 用的加粗版：alpha 膨胀一点再提对比，细笔锋才不会糊没。"""
    a = img.split()[-1]
    a2 = a.filter(ImageFilter.MaxFilter(2 * radius + 1)).point(lambda v: min(255, int(v * 1.35)))
    out = img.copy()
    out.putalpha(a2)
    rgb = out.convert('RGB').point(lambda v: max(0, int((v - 12) * 1.12)))
    rgb.putalpha(a2)
    return rgb


def main():
    if not SRC or not os.path.exists(SRC):
        raise SystemExit('用法: python tools/make-icon.py <源图路径>')
    os.makedirs(OUT, exist_ok=True)
    base = Image.open(SRC)
    print('  源图 %s %s' % (src_size := base.size, base.mode))

    art = tight_crop(paper_alpha(base))
    print('  去底+裁剪后 %s' % (art.size,))

    big = art.resize((1024, 1024), Image.LANCZOS)
    big.save(os.path.join(OUT, 'nysrf-1024.png'))
    big.resize((256, 256), Image.LANCZOS).save(os.path.join(OUT, 'nysrf-256.png'))

    # 精细版（大中尺寸）
    fine_sizes = [256, 128, 96, 64, 48]
    fine = art.resize((256, 256), Image.LANCZOS)
    fine.save(os.path.join(OUT, 'nysrf.ico'), sizes=[(s, s) for s in fine_sizes])

    # 小尺寸专用加粗版（16/24/32 用，混进同一个 ico 里更稳）
    small = thicken_small(art.resize((128, 128), Image.LANCZOS), radius=2)
    small.save(os.path.join(OUT, 'nysrf-tray.ico'), sizes=[(16, 16), (24, 24), (32, 32), (48, 48)])

    for f in sorted(os.listdir(OUT)):
        p = os.path.join(OUT, f)
        if os.path.isfile(p):
            print('  %-22s %8d B' % (f, os.path.getsize(p)))


if __name__ == '__main__':
    main()
