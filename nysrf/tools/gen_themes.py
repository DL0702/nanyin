# 批量生成 20 款推荐皮肤（.theme 文件）。
# 设计：与"可爱粉"同族的柔和渐变风——每款一套协调的
# 背景渐变 / 边框 / 拼音色 / 候选色 / 首选色 / 序号色，
# 直接写进 themes/ 目录，重启 server 后即出现在设置窗色卡里。
# 用法: python tools/gen_themes.py
import io
import os

OUT_DIR = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'themes')

# (文件名, 名称, 背景渐变起, 背景渐变止, 边框, 拼音色, 拼音高亮, 候选正文色, 首选色, 序号色)
THEMES = [
    ('21-mint-cream',   '薄荷奶绿', '#f0faf4', '#d8f3e3', '#bfe8d2', '#2a9d6e', '#34c08b', '#2f4a3e', '#34c08b', '#8fb8a3'),
    ('22-peach-soda',   '蜜桃气泡', '#fff5f0', '#ffe0d0', '#ffcdb8', '#e5654a', '#ff8a65', '#5a3d33', '#ff8a65', '#c9a294'),
    ('23-lemon-fizz',   '柠檬气泡', '#fffdf0', '#fff3c4', '#ffe89a', '#d9a520', '#f5c542', '#5a5230', '#f5c542', '#c9b878'),
    ('24-ocean-heart',  '海洋之心', '#f0f8ff', '#d6ecff', '#b8dcff', '#2a7fd4', '#3b9eff', '#2f4155', '#3b9eff', '#8fb3cc'),
    ('25-lavender',     '薰衣草田', '#f7f3ff', '#e8dfff', '#d8c8ff', '#7b5ce0', '#9b7bff', '#453a5c', '#9b7bff', '#a99cc4'),
    ('26-strawberry',   '草莓牛奶', '#fff0f5', '#ffd6e5', '#ffc0d4', '#e04a78', '#ff5c8a', '#5c3344', '#ff5c8a', '#cc8fa5'),
    ('27-matcha',       '抹茶拿铁', '#f5faf0', '#dff0d0', '#cde4b8', '#5f9c33', '#7cb342', '#3d4a30', '#7cb342', '#a3b892'),
    ('28-caramel',      '焦糖布丁', '#fff8f0', '#ffe8cc', '#ffdcb0', '#c47a3a', '#e8934a', '#54402f', '#e8934a', '#c4a888'),
    ('29-blueberry',    '蓝莓夜曲', '#f5f5ff', '#dcdcff', '#c8c8f5', '#4a5ab0', '#5c6bc0', '#333a54', '#5c6bc0', '#9a9cc4'),
    ('30-melon',        '蜜瓜苏打', '#f0fcf5', '#ccf5dd', '#b0ecc9', '#35a878', '#4dd0a0', '#2f4f42', '#4dd0a0', '#92c4ad'),
    ('31-sakura-fall',  '樱花落',   '#fff0f8', '#ffdceb', '#ffc8dd', '#e85c94', '#ff7ba8', '#5c3a4a', '#ff7ba8', '#cc94ab'),
    ('32-mango-ice',    '芒果冰',   '#fffbf0', '#ffeec2', '#ffe49a', '#d99600', '#ffb300', '#584e2f', '#ffb300', '#c9b478'),
    ('33-mist-blue',    '薄雾蓝',   '#f5faff', '#e0eeff', '#c8e0f8', '#3f96d6', '#64b5f6', '#33465c', '#64b5f6', '#96b5cc'),
    ('34-coral-sea',    '珊瑚海',   '#fff5f2', '#ffddd6', '#ffc8bc', '#e05548', '#ff6f61', '#5a3d38', '#ff6f61', '#cc9a92'),
    ('35-lime-soda',    '青柠汽水', '#f8fff0', '#e5ffc2', '#d4f59a', '#6da828', '#8bc34a', '#46522f', '#8bc34a', '#a8c488'),
    ('36-violet-rain',  '紫罗兰雨', '#faf5ff', '#eedcff', '#e0c8ff', '#8f5ce0', '#b388ff', '#493a5c', '#b388ff', '#ab9cc4'),
    ('37-honey-orange', '蜜糖橘',   '#fff9f0', '#ffe9c7', '#ffddad', '#e0821f', '#ff9f43', '#544332', '#ff9f43', '#c4ab8c'),
    ('38-glacier',      '冰川白',   '#f8fcfe', '#e8f4f8', '#d4eaf2', '#2f96b0', '#4fb3c9', '#33454c', '#4fb3c9', '#92b5bd'),
    ('39-rose-gold',    '玫瑰金',   '#fff8f5', '#ffe8dc', '#f8d4c0', '#c96f4a', '#e08e6d', '#543f36', '#e08e6d', '#c49a88'),
    ('40-graphite',     '石墨夜幕', '#2a2d34', '#1f2228', '#3a3f48', '#7cb8f0', '#64b5f6', '#d8dee6', '#64b5f6', '#6a7583'),
]

TEMPLATE = '''[meta]
name={name}
[window]
bg=gradient({bg1},{bg2},180)
border={border}
radius=14
padX=12
padY=9
shadow=1
[composition]
font=Microsoft YaHei
size=15
color={comp}
highlight={comp_hi}
[candidate]
font=Microsoft YaHei
size=14
firstSize=16
color={cand}
firstColor={first}
numberColor={num}
divider=#302A3140
selectStyle=tint
'''

written = 0
for (fname, cname, bg1, bg2, border, comp, comp_hi, cand, first, num) in THEMES:
    path = os.path.join(OUT_DIR, fname + '.theme')
    with io.open(path, 'w', encoding='utf-8', newline='') as f:
        f.write(TEMPLATE.format(name=cname, bg1=bg1, bg2=bg2, border=border, comp=comp,
                                comp_hi=comp_hi, cand=cand, first=first, num=num))
    written += 1
    print('wrote', path)

print('== %d themes generated ==' % written)
