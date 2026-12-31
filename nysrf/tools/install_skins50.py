# -*- coding: utf-8 -*-
"""把豆包生成的 50 组插画装成 nysrf 皮肤（themes/51-*.theme ~ themes/100-*.theme）。

输入：F:\\nysrf-skins\\<序号>-<中文名>-<k>.jpg（豆包 2720x1520 高清图）
逻辑复用 tools/install_skins.py：
  · 缩到 2000px 宽 → themes/img/<英文名>.jpg
  · 采样左侧 40% 留白区亮度 → 决定候选文字深/浅
  · 采样全图最饱和像素群 → 强调色
  · find_subject 估算主体归一化包围框 subjBox
  · 生成 themes/<NN>-<英文名>.theme（name=中文名）
跳过已存在的 theme 文件（幂等）。每个中文名只取第一张图。
"""
import io
import os
import glob as globmod
import colorsys

from PIL import Image

SRC_DIR = r'F:\nysrf-skins'
REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
IMG_DIR = os.path.join(REPO, 'themes', 'img')
THEME_DIR = os.path.join(REPO, 'themes')

# 序号、英文文件名、中文显示名（顺序与 skins-prompts.txt 一致）
SKINS = [
    (51,  'ink-wash',        '国风水墨远山'),
    (52,  'plum-blossom',    '国风梅花疏影'),
    (53,  'orchid',          '国风幽兰'),
    (54,  'bamboo-grove',    '国风竹林'),
    (55,  'chrysanthemum',   '国风秋菊'),
    (56,  'great-wall',      '国风长城'),
    (57,  'crane',           '国风白鹤'),
    (58,  'goldfish',        '国风锦鲤'),
    (59,  'lotus',           '国风荷塘'),
    (60,  'peony',           '国风牡丹'),
    (61,  'snowy-mountain',  '雪岭晨曦'),
    (62,  'desert',          '大漠孤烟'),
    (63,  'waterfall',       '飞瀑流泉'),
    (64,  'aurora',          '极光之夜'),
    (65,  'milkyway',        '银河拱桥'),
    (66,  'sunset-sea',      '海上落日'),
    (67,  'coral-reef',      '珊瑚礁'),
    (68,  'lighthouse',      '灯塔夜航'),
    (69,  'autumn-forest',   '秋林尽染'),
    (70,  'pine-mist',       '松间晨雾'),
    (71,  'wildflower',      '野花原野'),
    (72,  'wheat-field',     '金色麦田'),
    (73,  'tea-garden',      '茶园春色'),
    (74,  'lavender-field',  '薰衣草海'),
    (75,  'sunflower',       '向日葵田'),
    (76,  'cat-window',      '窗台猫'),
    (77,  'fox',             '雪地狐狸'),
    (78,  'owl',             '夜猫头鹰'),
    (79,  'deer',            '林间小鹿'),
    (80,  'whale',           '深海鲸落'),
    (81,  'butterfly',       '蝶舞花园'),
    (82,  'panda',           '竹林熊猫'),
    (83,  'hummingbird',     '蜂鸟花蜜'),
    (84,  'koi',             '和风锦鲤'),
    (85,  'torii',           '鸟居夕照'),
    (86,  'sakura-bridge',   '樱花小桥'),
    (87,  'train',           '铁轨黄昏'),
    (88,  'vending',         '街角夜灯'),
    (89,  'rooftop',         '天台晚风'),
    (90,  'subway',          '地铁站台'),
    (91,  'rainy-street',    '雨夜街道'),
    (92,  'cafe',            '街边咖啡'),
    (93,  'cyber',           '赛博霓虹'),
    (94,  'circuit',         '芯片之城'),
    (95,  'space-station',   '太空舱窗'),
    (96,  'robot',           '机械伙伴'),
    (97,  'geometry',        '几何拼贴'),
    (98,  'fluid',           '流体渐变'),
    (99,  'paper-cut',       '剪纸层叠'),
    (100, 'glass',           '玻璃折射'),
]


def hexs(rgb):
    return '#%02x%02x%02x' % rgb


def find_subject(img):
    """估算主体（右侧）的归一化 bbox (x,y,w,h)，失败返回 None。"""
    SW, SH = 240, 60
    sm = img.resize((SW, SH))
    px = sm.load()

    def row_avg(x0, x1, y):
        r = g = b = 0
        n = 0
        for x in range(x0, x1):
            p = px[x, y]
            r += p[0]
            g += p[1]
            b += p[2]
            n += 1
        return (r / n, g / n, b / n)

    base = [row_avg(0, 8, y) for y in range(SH)]
    xs, ys = [], []
    for y in range(SH):
        ax, ay, az = base[y]
        bx, by, bz = base[(y + SH // 4) % SH]
        dx, dy, dz = (bx - ax), (by - ay), (bz - az)
        for x in range(SW // 3, SW):
            r, g, b = px[x, y]
            ex = ax + dx * (x - 8)
            ey = ay + dy * (x - 8)
            ez = az + dz * (x - 8)
            if abs(r - ex) + abs(g - ey) + abs(b - ez) > 60:
                xs.append(x)
                ys.append(y)
    if len(xs) < 40:
        return None
    x0 = min(xs) / SW
    x1 = (max(xs) + 1) / SW
    y0 = min(ys) / SH
    y1 = (max(ys) + 1) / SH
    pad = 0.05
    x0 = max(0.0, x0 - pad)
    y0 = max(0.0, y0 - pad)
    x1 = min(1.0, x1 + pad)
    y1 = min(1.0, y1 + pad)
    if x1 - x0 < 0.08 or y1 - y0 < 0.25:
        return None
    return (x0, y0, x1 - x0, y1 - y0)


def analyze(path):
    img = Image.open(path).convert('RGB')
    small = img.resize((240, 60))
    left = small.crop((4, 12, 96, 48))
    lpx = list(left.getdata())
    lr = sum(p[0] for p in lpx) // len(lpx)
    lg = sum(p[1] for p in lpx) // len(lpx)
    lb = sum(p[2] for p in lpx) // len(lpx)
    lum = 0.299 * lr + 0.587 * lg + 0.114 * lb
    bg = (lr, lg, lb)
    tiny = img.resize((120, 30))
    acc, n = [0, 0, 0], 0
    for (r, g, b) in tiny.getdata():
        h, s, v = colorsys.rgb_to_hsv(r / 255, g / 255, b / 255)
        if s > 0.35 and 0.25 < v < 0.92:
            acc[0] += r
            acc[1] += g
            acc[2] += b
            n += 1
    if n >= 30:
        accent = tuple(int(c / n) for c in acc)
        h, s, v = colorsys.rgb_to_hsv(accent[0] / 255, accent[1] / 255, accent[2] / 255)
        v = min(v, 0.72)
        s = max(s, 0.45)
        r2, g2, b2 = colorsys.hsv_to_rgb(h, s, v)
        accent = (int(r2 * 255), int(g2 * 255), int(b2 * 255))
    else:
        accent = (224, 85, 72)
    return lum, accent, bg


def main():
    os.makedirs(IMG_DIR, exist_ok=True)
    files = globmod.glob(os.path.join(SRC_DIR, '*.jpg'))
    print('源图 %d 张' % len(files))

    # 按中文名建索引（文件名形如 01-国风水墨远山-1.jpg）
    by_name = {}
    for f in files:
        base = os.path.splitext(os.path.basename(f))[0]
        parts = base.split('-')
        if len(parts) >= 2:
            name = parts[1]
            # 同一套多张时保留最大的一张
            if name not in by_name or os.path.getsize(f) > os.path.getsize(by_name[name]):
                by_name[name] = f

    made, skipped = 0, 0
    for idx, en, cn in SKINS:
        theme_path = os.path.join(THEME_DIR, '%d-%s.theme' % (idx, en))
        if os.path.exists(theme_path):
            skipped += 1
            continue
        src = by_name.get(cn)
        if not src:
            print('  缺图: %-6s %s' % (cn, en))
            continue
        try:
            lum, accent, bg = analyze(src)
            img = Image.open(src).convert('RGB')
            w, h = img.size
            target_w = 2000
            if w > target_w:
                img = img.resize((target_w, max(1, round(h * target_w / w))), Image.LANCZOS)
            img_rel = 'img\\%s.jpg' % en
            img_path = os.path.join(IMG_DIR, '%s.jpg' % en)
            img.save(img_path, 'JPEG', quality=88)

            if lum > 150:
                cand, num = '#3D3D3D', '#8C8C8C'
            else:
                cand, num = '#F2F2F2', '#9AA0A6'
            comp = comp_hi = hexs(accent)
            subj = find_subject(img)
            subj_line = ('subjBox=%.3f,%.3f,%.3f,%.3f\n' % subj) if subj else ''
            border = hexs(accent)

            theme = (
                '[meta]\n'
                'name=%s\n'
                '[window]\n'
                'bg=gradient(%s,%s,180)\n'
                'bgImage=%s\n'
                '%s'
                'border=%s\n'
                'radius=14\n'
                'padX=12\n'
                'padY=9\n'
                'shadow=1\n'
                '[composition]\n'
                'font=Microsoft YaHei\n'
                'size=15\n'
                'color=%s\n'
                'highlight=%s\n'
                '[candidate]\n'
                'font=Microsoft YaHei\n'
                'size=14\n'
                'firstSize=16\n'
                'color=%s\n'
                'firstColor=%s\n'
                'numberColor=%s\n'
                'divider=#302A3140\n'
                'selectStyle=tint\n'
            ) % (cn, hexs(bg), hexs(bg), img_rel, subj_line, border, comp, comp_hi, cand, comp,
                 num)
            io.open(theme_path, 'w', encoding='utf-8', newline='\n').write(theme)
            made += 1
            print('  ✓ %-3d %-14s %s  lum=%.0f accent=%s' % (idx, cn, en, lum, hexs(accent)))
        except Exception as e:
            print('  ✗ %s %s: %s' % (cn, en, e))

    print('\n完成: 新建 %d 套, 跳过已存在 %d 套' % (made, skipped))


if __name__ == '__main__':
    main()
