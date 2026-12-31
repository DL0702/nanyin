# 把 F:\Downloads 里的 22 张插画批量装成皮肤。
# 每张图：
#   1) 缩到 2000px 宽存为 themes/img/skin-NN.jpg（原图 2-4MB PNG 太大）
#   2) 采样左侧留白区亮度 -> 决定候选文字用深色还是浅色（保证可读）
#   3) 采样全图最饱和色 -> 作为拼音/首选强调色
#   4) 生成 themes/41-skin-NN.theme（bgImage 让候选窗用这张图）
# 输入路径与输出目录都固定，不接受命令行路径参数。
import io
import os
import colorsys
import glob as globmod

from PIL import Image

DOWNLOADS = r'F:\Downloads'
REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
IMG_DIR = os.path.join(REPO, 'themes', 'img')
THEME_DIR = os.path.join(REPO, 'themes')


def hexs(rgb):
    return '#%02x%02x%02x' % rgb


def find_subject(img):
    """估算主体（右侧角色）的归一化 bbox (x,y,w,h)，失败返回 None。
    背景模型：左边缘区域逐行平均色 + 向右的线性漂移（这些插画都是平滑渐变底），
    右半区中与背景差异显著的像素视为主体；再按检测到的包围框加边距。"""
    SW, SH = 240, 60
    sm = img.resize((SW, SH))
    px = sm.load()

    def row_avg(x0, x1, y):
        r = g = b = 0
        for x in range(x0, x1):
            p = px[x, y]
            r += p[0]
            g += p[1]
            b += p[2]
        n = x1 - x0
        return (r / n, g / n, b / n)

    bg_a = [row_avg(2, 14, y) for y in range(SH)]   # 约 0.8%..6%
    bg_b = [row_avg(40, 52, y) for y in range(SH)]  # 约 17%..22%
    xs = []
    ys = []
    for y in range(SH):
        ax, ay, az = bg_a[y]
        bx, by, bz = bg_b[y]
        dx = (bx - ax) / 30.0
        dy = (by - ay) / 30.0
        dz = (bz - az) / 30.0
        for x in range(int(SW * 0.55), SW):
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
    """返回 (亮度, 强调色 RGB, 左侧背景平均色)。"""
    img = Image.open(path).convert('RGB')
    small = img.resize((240, 60))
    # 左侧 40%（候选文字区）平均亮度
    left = small.crop((4, 12, 96, 48))
    lpx = list(left.getdata())
    lr = sum(p[0] for p in lpx) // len(lpx)
    lg = sum(p[1] for p in lpx) // len(lpx)
    lb = sum(p[2] for p in lpx) // len(lpx)
    lum = 0.299 * lr + 0.587 * lg + 0.114 * lb
    bg = (lr, lg, lb)
    # 全图最饱和的像素群（排除过亮/过暗），用于强调色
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
        # 强调色压暗一点保证与浅底的对比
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
    # 只取带编号的 22 张（(1)..(22)），旧的两张无编号不要
    numbered = []
    for p in globmod.glob(os.path.join(DOWNLOADS, 'N+Y*.png')):
        base = os.path.basename(p)
        if '(' in base and ')' in base:
            numbered.append(p)

    def num_of(path):
        base = os.path.basename(path)
        lp = base.rindex('(')
        rp = base.rindex(')')
        return int(base[lp + 1:rp])

    numbered.sort(key=num_of)
    print('found %d numbered images' % len(numbered))

    made = 0
    for idx, path in enumerate(numbered, start=1):
        lum, accent, bg = analyze(path)
        # 存缩图
        img = Image.open(path).convert('RGB')
        w, h = img.size
        target_w = 2000
        if w > target_w:
            img = img.resize((target_w, max(1, round(h * target_w / w))), Image.LANCZOS)
        img_rel = 'img\\skin-%02d.jpg' % idx
        img_path = os.path.join(IMG_DIR, 'skin-%02d.jpg' % idx)
        img.save(img_path, 'JPEG', quality=88)

        # 文字色：左侧亮 -> 深色字；左侧暗 -> 浅色字
        if lum > 150:
            cand, num = '#3D3D3D', '#8C8C8C'
            comp, comp_hi = accent, accent
        else:
            cand, num = '#F2F2F2', '#9AA0A6'
            comp, comp_hi = accent, accent

        # 人物包围框（归一化）：竖排用它在完整人物区内取景，保证人物不被裁
        subj = find_subject(img)

        theme = (
            '[meta]\n'
            'name=插画%02d\n'
            '[window]\n'
            'bg=gradient(%s,%s,180)\n'
            'bgImage=%s\n'
            'subjBox=%s\n'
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
        ) % (idx, hexs(bg), hexs(bg), img_rel,
             ('%.3f,%.3f,%.3f,%.3f' % subj) if subj else '', hexs(accent), comp, comp_hi,
             cand, hexs(accent), num)  # 注意 firstColor 必须 hexs(accent)——曾误传元组，
        #                                       颜色解析失败回退默认绿（主题"变色"排查了半天）

        fname = '41-skin-%02d.theme' % idx
        with io.open(os.path.join(THEME_DIR, fname), 'w', encoding='utf-8', newline='') as f:
            f.write(theme)
        made += 1
        print('%s  lum=%.0f accent=%s subj=%s -> %s' %
              (os.path.basename(path), lum, hexs(accent),
               ('%.2f,%.2f,%.2f,%.2f' % subj) if subj else 'none', fname))

    print('== %d illustration skins installed ==' % made)


if __name__ == '__main__':
    main()
