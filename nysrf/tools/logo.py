#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""生成 nysrf 输入法 logo 候选方案（N + Y 字形，Y 的右臂与下竖为毛笔笔锋）。

设计要点（按用户要求）：
  * 字形用字母 N 与 Y；
  * **Y 的右臂 + 下竖**合并成一笔毛笔笔画 —— 即从右上起笔、写到中宫转折、
    再顺势下行收笔，形成毛笔的"中锋"折笔；
  * Y 的左臂保持几何直线，与毛笔一笔形成粗细/刚柔对比；
  * N 为几何字形（其中"飞白版"给 N 也加一点笔意）。

笔锋画法：不用笔刷贴图，而是把**贝塞尔中心线**按参数采样成"中心线 + 变宽"的
闭合多边形再填充 —— 宽度沿路径变化（起笔尖 → 中段最粗 → 收笔尖），就有毛笔的
起收笔与提按感；干笔（飞白）用沿法线方向的随机细缝挖出来。

输出：G:\\nysrf\\logo\\*.png（每个方案一张 + 一张拼接对比图）
"""
import math
import os
import random

from PIL import Image, ImageDraw, ImageFilter, ImageFont

OUT = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'logo')
OUT = os.path.abspath(OUT)
SS = 4          # 超采样倍数（先大后缩，边缘平滑）
W = 1024        # 逻辑画布边长
CANVAS = W * SS

INK = (26, 26, 30, 255)
PAPER = (250, 249, 246, 255)
SEAL = (176, 42, 38, 255)


# ---------------------------------------------------------------- 基础几何
def bezier(p0, p1, p2, p3, t):
    u = 1 - t
    return (u * u * u * p0[0] + 3 * u * u * t * p1[0] + 3 * u * t * t * p2[0] + t * t * t * p3[0],
            u * u * u * p0[1] + 3 * u * u * t * p1[1] + 3 * u * t * t * p2[1] + t * t * t * p3[1])


def stroke_polygon(ctrl, wmax, n=240, taper=(0.10, 0.62, 0.30), bias=0.5):
    """把三次贝塞尔（ctrl = 4 个点）变成"中心线 + 变宽"的闭合多边形。

    taper=(起笔系数, 中段位置, 收笔系数)：宽度按 t 的幂次上升再下降，
    模拟毛笔起笔尖、中段按下去最粗、收笔再尖出去。
    bias>0.5 时最粗处更靠后（像"提按"晚一点）。
    """
    ts = [i / (n - 1) for i in range(n)]
    pts, widths = [], []
    a, m, b = taper
    for t in ts:
        pts.append(bezier(*ctrl, t))
        # 两段幂曲线拼出"细-粗-细"，最粗位置在 m
        if t <= m:
            k = (t / m) ** a if m > 0 else 1.0
        else:
            k = ((1 - t) / (1 - m)) ** b if m < 1 else 1.0
        widths.append(max(1.0, wmax * k))
    left, right = [], []
    for i, (x, y) in enumerate(pts):
        if i == 0:
            dx, dy = pts[1][0] - x, pts[1][1] - y
        elif i == len(pts) - 1:
            dx, dy = x - pts[-2][0], y - pts[-2][1]
        else:
            dx, dy = pts[i + 1][0] - pts[i - 1][0], pts[i + 1][1] - pts[i - 1][1]
        ln = math.hypot(dx, dy) or 1.0
        nx, ny = -dy / ln, dx / ln
        w = widths[i] / 2
        left.append((x + nx * w, y + ny * w))
        right.append((x - nx * w, y - ny * w))
    return left + right[::-1], pts, widths


def draw_stroke(draw, ctrl, wmax, color=INK, **kw):
    poly, _, _ = stroke_polygon(ctrl, wmax, **kw)
    draw.polygon(poly, fill=color)


def draw_segment(draw, p0, p1, width, color=INK, cap=True):
    draw.line([p0, p1], fill=color, width=int(width))
    if cap:
        r = width / 2
        for p in (p0, p1):
            draw.ellipse([p[0] - r, p[1] - r, p[0] + r, p[1] + r], fill=color)


def feibai(img, ctrl, wmax, amount=0.18, seed=7):
    """飞白：干笔的枯丝感。

    第一版沿法线画满整条线，结果**像条形码**（太密太规则）。改成：
      * 只挑很少的位置（amount 默认 0.18）；
      * 每处只画**很短**的一段（沿笔画方向只跨 1 个采样间隔）；
      * 长度、粗细、角度都加大随机，并让靠近笔画边缘的更细；
    这样才是几缕枯丝，而不是规则条纹。
    """
    rnd = random.Random(seed)
    _, pts, widths = stroke_polygon(ctrl, wmax)
    layer = Image.new('L', img.size, 0)
    d = ImageDraw.Draw(layer)
    n = len(pts)
    i = 4
    while i < n - 4:
        i += rnd.randint(2, 7)
        if rnd.random() > amount:
            continue
        x, y = pts[i]
        tx, ty = pts[i + 1][0] - pts[i - 1][0], pts[i + 1][1] - pts[i - 1][1]
        ln = math.hypot(tx, ty) or 1.0
        tx, ty = tx / ln, ty / ln
        nx, ny = -ty, tx
        half = widths[i] / 2
        off = rnd.uniform(-0.7, 0.7) * half            # 离中线的偏移
        keep = 1.0 - abs(off) / (half + 1e-6)           # 越靠边越细
        seg = ln * rnd.uniform(0.5, 2.2) * SS           # 沿笔画方向那段的长度
        ang = rnd.uniform(-0.28, 0.28)                  # 相对法线偏一点角度
        ca, sa = math.cos(ang), math.sin(ang)
        ux, uy = nx * ca - ny * sa, nx * sa + ny * ca
        cx, cy = x + nx * off, y + ny * off
        a = (cx - ux * seg / 2, cy - uy * seg / 2)
        b = (cx + ux * seg / 2, cy + uy * seg / 2)
        d.line([a, b], fill=255, width=max(1, int(rnd.uniform(0.8, 2.2) * SS * keep)))
    layer = layer.filter(ImageFilter.GaussianBlur(0.5 * SS))
    # 只在笔画覆盖的区域内挖
    stroke = Image.new('L', img.size, 0)
    poly, _, _ = stroke_polygon(ctrl, wmax)
    ImageDraw.Draw(stroke).polygon(poly, fill=255)
    layer = Image.composite(layer, Image.new('L', img.size, 0), stroke)
    img.paste((255, 255, 255, 255), (0, 0), layer)


def new_canvas(bg=PAPER):
    img = Image.new('RGBA', (CANVAS, CANVAS), bg)
    return img, ImageDraw.Draw(img)


def downsample(img, size=W):
    return img.resize((size, size), Image.LANCZOS)


def s(v):
    return v * SS


# ---------------------------------------------------------------- 方案
def geom_N(draw, color=INK, w=34):
    """几何 N：两竖 + 一斜。"""
    x0, x1, y0, y1 = 236, 424, 352, 712
    draw_segment(draw, (s(x0), s(y0)), (s(x0), s(y1)), s(w), color)
    draw_segment(draw, (s(x1), s(y0)), (s(x1), s(y1)), s(w), color)
    draw_segment(draw, (s(x0), s(y0)), (s(x1), s(y1)), s(w), color)


def brush_Y_ctrl(scale=1.0, dx=0, dy=0):
    """Y 右臂 + 下竖 的毛笔一笔：右上起笔 -> 中宫转折 -> 顺势下行收笔。"""
    def P(x, y):
        return (s(x * scale + dx), s(y * scale + dy))
    return [P(806, 350), P(742, 470), P(690, 556), P(690, 726)]


def left_arm(draw, color=INK, w=30, scale=1.0, dx=0, dy=0):
    def P(x, y):
        return (s(x * scale + dx), s(y * scale + dy))
    draw_segment(draw, P(574, 350), P(690, 556), s(w), color)


def logo_flat():
    """方案 1：基线版 —— 墨黑几何 N + 毛笔 Y，宣纸底。"""
    img, d = new_canvas()
    geom_N(d)
    left_arm(d, w=28)
    draw_stroke(d, brush_Y_ctrl(), s(62), taper=(0.08, 0.55, 0.22))
    # 收笔处一点墨点
    d.ellipse([s(676), s(716), s(706), s(746)], fill=INK)
    return downsample(img)


def logo_seal():
    """方案 2：印章版 —— 朱红方印，N+Y 白文（白字刻在红印上）。

    第一版画了"红框 + 白底 + 白字"，结果**白底白字什么都看不见**（整张图只剩一个空红框）。
    改成经典白文印：整块朱红 + 白色字。
    """
    img, d = new_canvas(bg=(255, 255, 255, 255))
    m = 150
    d.rounded_rectangle([s(m), s(m), s(W - m), s(W - m)], radius=s(28), fill=SEAL)
    white = (255, 255, 255, 255)
    # 在印面里重画（缩小到印面内）
    def P(x, y):
        k = 0.72
        return (s(512 + (x - 512) * k), s(512 + (y - 512) * k))
    for a, b in [((236, 352), (236, 712)), ((424, 352), (424, 712)), ((236, 352), (424, 712))]:
        draw_segment(d, P(*a), P(*b), s(30), white)
    draw_segment(d, P(574, 350), P(690, 556), s(26), white)
    ctrl = [P(*p) for p in [(806, 350), (742, 470), (690, 556), (690, 726)]]
    draw_stroke(d, ctrl, s(54), color=white, taper=(0.08, 0.55, 0.22))
    return downsample(img)


def logo_dominant():
    """方案 3：毛笔为主 —— 笔锋放大成主体，N 退为小字标记。"""
    img, d = new_canvas()
    ctrl = [(s(880), s(300)), (s(724), s(452)), (s(650), s(560)), (s(650), s(790))]
    draw_stroke(d, ctrl, s(96), taper=(0.06, 0.52, 0.16))
    feibai(img, ctrl, s(96), amount=0.45, seed=11)
    # 左臂
    draw_segment(d, (s(486), s(300)), (s(650), s(560)), s(34))
    # 小 N：右下角
    x0, x1, y0, y1 = 210, 320, 690, 800
    draw_segment(d, (s(x0), s(y0)), (s(x0), s(y1)), s(22))
    draw_segment(d, (s(x1), s(y0)), (s(x1), s(y1)), s(22))
    draw_segment(d, (s(x0), s(y0)), (s(x1), s(y1)), s(22))
    return downsample(img)


def logo_appicon():
    """方案 4：应用图标 —— 墨蓝渐变圆角方，白色 monogram（任务栏/开始菜单用）。"""
    img = Image.new('RGBA', (CANVAS, CANVAS), (0, 0, 0, 0))
    grad = Image.new('RGBA', (CANVAS, CANVAS))
    gd = ImageDraw.Draw(grad)
    for y in range(CANVAS):
        t = y / CANVAS
        r = int(28 + 22 * t)
        g = int(44 + 34 * t)
        b = int(76 + 46 * t)
        gd.line([(0, y), (CANVAS, y)], fill=(r, g, b, 255))
    mask = Image.new('L', (CANVAS, CANVAS), 0)
    ImageDraw.Draw(mask).rounded_rectangle([0, 0, CANVAS - 1, CANVAS - 1], radius=s(112), fill=255)
    img.paste(grad, (0, 0), mask)
    d = ImageDraw.Draw(img)
    white = (255, 255, 255, 255)
    def P(x, y, k=0.74):
        return (s(512 + (x - 512) * k), s(512 + (y - 512) * k))
    for a, b in [((236, 352), (236, 712)), ((424, 352), (424, 712)), ((236, 352), (424, 712))]:
        draw_segment(d, P(*a), P(*b), s(30), white)
    draw_segment(d, P(574, 350), P(690, 556), s(26), white)
    ctrl = [P(*p) for p in [(806, 350), (742, 470), (690, 556), (690, 726)]]
    draw_stroke(d, ctrl, s(56), color=white, taper=(0.08, 0.55, 0.22))
    return downsample(img)


def logo_feibai():
    """方案 5：飞白版 —— N 也带笔意，Y 用干笔枯丝。"""
    img, d = new_canvas()
    # N 当三笔写，每笔都带一点提按
    draw_stroke(d, [(s(238), s(350)), (s(232), s(540)), (s(240), s(600)), (s(238), s(712))],
                s(40), taper=(0.20, 0.45, 0.25))
    draw_stroke(d, [(s(424), s(350)), (s(430), s(540)), (s(422), s(600)), (s(424), s(712))],
                s(40), taper=(0.20, 0.45, 0.25))
    draw_stroke(d, [(s(238), s(352)), (s(300), s(470)), (s(370), s(590)), (s(424), s(710))],
                s(38), taper=(0.12, 0.5, 0.3))
    left_arm(d, w=30)
    ctrl = brush_Y_ctrl()
    draw_stroke(d, ctrl, s(64), taper=(0.06, 0.55, 0.18))
    feibai(img, ctrl, s(64), amount=0.6, seed=23)
    return downsample(img)


def logo_tray():
    """方案 6：托盘小图标 —— 16/32/48 px 可读的极简版。"""
    img = Image.new('RGBA', (CANVAS, CANVAS), (0, 0, 0, 0))
    d = ImageDraw.Draw(img)
    m = 96
    d.rounded_rectangle([s(m), s(m), s(W - m), s(W - m)], radius=s(150), fill=INK)
    white = (255, 255, 255, 255)
    def P(x, y, k=0.62):
        return (s(512 + (x - 512) * k), s(512 + (y - 512) * k))
    for a, b in [((236, 352), (236, 712)), ((424, 352), (424, 712)), ((236, 352), (424, 712))]:
        draw_segment(d, P(*a), P(*b), s(44), white)
    draw_segment(d, P(574, 350), P(690, 556), s(40), white)
    ctrl = [P(*p) for p in [(806, 350), (742, 470), (690, 556), (690, 726)]]
    draw_stroke(d, ctrl, s(74), color=white, taper=(0.08, 0.55, 0.22))
    full = downsample(img)
    full.save(os.path.join(OUT, '06-tray-256.png'))
    for sz in (48, 32, 16):
        full.resize((sz, sz), Image.LANCZOS).save(os.path.join(OUT, '06-tray-%d.png' % sz))
    return full


def main():
    os.makedirs(OUT, exist_ok=True)
    makes = [
        ('01-flat', logo_flat),
        ('02-seal', logo_seal),
        ('03-brush-dominant', logo_dominant),
        ('04-appicon', logo_appicon),
        ('05-feibai', logo_feibai),
        ('06-tray', logo_tray),
    ]
    imgs = []
    for name, fn in makes:
        im = fn()
        p = os.path.join(OUT, name + '.png')
        im.save(p)
        print('  %-22s %s' % (name + '.png', im.size))
        imgs.append((name, im))

    # 拼接对比图：3 列
    cols, cell, pad = 3, 512, 28
    rows = (len(imgs) + cols - 1) // cols
    sheet = Image.new('RGBA', (cols * cell + (cols + 1) * pad,
                               rows * cell + (rows + 1) * pad), (238, 236, 232, 255))
    for i, (name, im) in enumerate(imgs):
        r, c = divmod(i, cols)
        x = pad + c * (cell + pad)
        y = pad + r * (cell + pad)
        bg = Image.new('RGBA', (cell, cell), (255, 255, 255, 255))
        bg.alpha_composite(im.resize((cell, cell), Image.LANCZOS))
        sheet.alpha_composite(bg, (x, y))
    sheet.convert('RGB').save(os.path.join(OUT, '00-对比图.png'), quality=95)
    print('  00-对比图.png')


if __name__ == '__main__':
    main()
