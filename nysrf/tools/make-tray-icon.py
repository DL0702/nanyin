#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""生成**托盘专用**图标：带底板的版本。

为什么需要单独做：nysrf-tray.ico 原来只是"把 logo 缩小 + 加粗"，而 logo 本身是
**墨黑笔锋** —— 画在 Windows 的**深色任务栏**上等于隐形（用户看到的就是一个空白方块）。
托盘图标必须在深色和浅色任务栏上都看得见，所以这里改成：
    圆角方形底板（用 logo 里的青绿色，饱和度高）+ 白色笔锋
白字在深底、青绿底板在浅底上都清晰。

做法：读 assets/icons/nysrf-256.png（已去底、带 alpha 的笔锋），
把 RGB 全刷成白色、保留 alpha 得到"白色笔锋"，再把它合成到青绿圆角底板上，
最后导出 16/20/24/32/40/48/64 多尺寸 ICO。
"""
import os
import sys

from PIL import Image, ImageDraw, ImageFilter

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SRC = os.path.join(ROOT, 'assets', 'icons', 'nysrf-256.png')
OUT = os.path.join(ROOT, 'assets', 'icons', 'nysrf-tray.ico')

# 底板色：取 logo 里那个青绿（饱和、明度适中），深浅任务栏上都跳得出来
PLATE = (52, 178, 152, 255)   # 比 logo 原色更亮一档：深色任务栏上 16px 也跳得出来
SIZES = [16, 20, 24, 32, 40, 48, 64]


def build(size):
    art = Image.open(SRC).convert('RGBA').resize((size, size), Image.LANCZOS)
    # 白色笔锋：只改 RGB，alpha 原样
    glyph = Image.new('RGBA', art.size, (255, 255, 255, 0))
    glyph.putalpha(art.split()[-1])

    plate = Image.new('RGBA', art.size, (0, 0, 0, 0))
    d = ImageDraw.Draw(plate)
    pad = max(1, round(size * 0.04))
    radius = max(2, round(size * 0.22))
    d.rounded_rectangle([pad, pad, size - 1 - pad, size - 1 - pad], radius=radius, fill=PLATE)

    # 笔锋缩到 74% 居中放到底板上，四周留点呼吸
    inner = max(5, round(size * (0.86 if size <= 24 else 0.74)))
    g = glyph.resize((inner, inner), Image.LANCZOS)
    off = (size - inner) // 2
    # 小尺寸先轻微加粗，否则笔锋细节会糊没
    if size <= 24:
        a = g.split()[-1].filter(ImageFilter.MaxFilter(3 if size > 16 else 5))
        g.putalpha(a)
    plate.alpha_composite(g, (off, off))
    return plate


def main():
    if not os.path.exists(SRC):
        raise SystemExit('缺少 ' + SRC + '（先跑 tools/make-icon.py）')
    frames = [build(s) for s in SIZES]
    frames[-1].save(OUT, sizes=[(s, s) for s in SIZES])
    print('  已生成 %s（%s）' % (OUT, ', '.join('%dpx' % s for s in SIZES)))
    # 另存一张放大预览（深底 + 浅底各一份，方便肉眼判断对比度）
    for bgname, bg in (('dark', (32, 32, 32, 255)), ('light', (243, 243, 243, 255))):
        cell = 128
        sheet = Image.new('RGBA', (cell * 3, cell * 2), bg)
        for i, s in enumerate([16, 32, 48]):
            im = frames[SIZES.index(s)].resize((s, s), Image.NEAREST)
            sheet.alpha_composite(im, (i * cell + (cell - s) // 2, (cell - s) // 2))
            im2 = frames[SIZES.index(s)].resize((s * 2, s * 2), Image.LANCZOS)
            sheet.alpha_composite(im2, (i * cell + max(0, (cell - s * 2) // 2), cell + max(0, (cell - s * 2) // 2)))
        p = os.path.join(ROOT, 'assets', 'icons', '00-托盘预览-%s.png' % bgname)
        sheet.convert('RGB').save(p)
        print('  ' + p)


if __name__ == '__main__':
    main()
