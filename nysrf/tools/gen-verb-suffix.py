# -*- coding: utf-8 -*-
# 从常用动作动词 + 了/着/过/掉/到/完/给 生成组合候选（候选表，不直接写 extra）
import struct, io, sys

root = r"G:\nysrf"

# 常用动作动词（单字，排除判断/助动词；避免多音字误配的词见 EXCLUDE）
verbs = (
    "听看说想讲问答叫喊笑哭唱跳玩学做写读抄画拍打洗擦刷扫拖剪切割削煮炒烤蒸炸煎泡烧热"
    "吃喝咬嚼吞吸抽吹吐买卖借送寄发拿放搬抬举背抱扶推拉拔插装卸拆修建造种养杀砍摘"
    "穿脱戴带解开锁绑包盖捂藏找搜寻查数算加减乘除改换删清扔丢留存取交填录印试用"
    "花省攒赚赔输赢赶追躲跑走爬躺坐站蹲靠停住睡醒起转翻倒摆挂贴理收拾捡浇点熄灭"
    "抄擦拍按拖推拉提举握抓捏揉搓撕扯折"
)
verbs = list(dict.fromkeys(verbs))

# 多音字/误配风险手动剔除或覆写拼音
EXCLUDE = {"还", "系", "倒", "削", "嚼", "数", "切", "藏", "教", "折", "着", "了", "过", "的", "得"}
OVERRIDE = {"听": "ting", "看": "kan", "说": "shuo", "想": "xiang", "讲": "jiang", "问": "wen",
            "答": "da", "叫": "jiao", "喊": "han", "笑": "xiao", "哭": "ku", "唱": "chang",
            "跳": "tiao", "玩": "wan", "学": "xue", "做": "zuo", "写": "xie", "读": "du",
            "抄": "chao", "画": "hua", "拍": "pai", "打": "da", "洗": "xi", "擦": "ca",
            "刷": "shua", "扫": "sao", "拖": "tuo", "剪": "jian", "切": "qie", "割": "ge",
            "削": "xiao", "煮": "zhu", "炒": "chao", "烤": "kao", "蒸": "zheng", "炸": "zha",
            "煎": "jian", "泡": "pao", "烧": "shao", "热": "re", "吃": "chi", "喝": "he",
            "咬": "yao", "嚼": "jiao", "吞": "tun", "吸": "xi", "抽": "chou", "吹": "chui",
            "吐": "tu", "买": "mai", "卖": "mai", "借": "jie", "送": "song", "寄": "ji",
            "发": "fa", "拿": "na", "放": "fang", "搬": "ban", "抬": "tai", "举": "ju",
            "背": "bei", "抱": "bao", "扶": "fu", "推": "tui", "拉": "la", "拔": "ba",
            "插": "cha", "装": "zhuang", "卸": "xie", "拆": "chai", "修": "xiu", "建": "jian",
            "造": "zao", "种": "zhong", "养": "yang", "杀": "sha", "砍": "kan", "摘": "zhai",
            "穿": "chuan", "脱": "tuo", "戴": "dai", "带": "dai", "系": "ji", "解": "jie",
            "开": "kai", "锁": "suo", "绑": "bang", "包": "bao", "盖": "gai", "捂": "wu",
            "藏": "cang", "找": "zhao", "搜": "sou", "寻": "xun", "查": "cha", "数": "shu",
            "算": "suan", "加": "jia", "减": "jian", "乘": "cheng", "除": "chu", "改": "gai",
            "换": "huan", "删": "shan", "清": "qing", "扔": "reng", "丢": "diu", "留": "liu",
            "存": "cun", "取": "qu", "交": "jiao", "填": "tian", "录": "lu", "印": "yin",
            "试": "shi", "用": "yong", "花": "hua", "省": "sheng", "攒": "zan", "赚": "zhuan",
            "赔": "pei", "输": "shu", "赢": "ying", "赶": "gan", "追": "zhui", "躲": "duo",
            "跑": "pao", "走": "zou", "爬": "pa", "躺": "tang", "坐": "zuo", "站": "zhan",
            "蹲": "dun", "靠": "kao", "停": "ting", "住": "zhu", "睡": "shui", "醒": "xing",
            "起": "qi", "转": "zhuan", "翻": "fan", "倒": "dao", "摆": "bai", "挂": "gua",
            "贴": "tie", "理": "li", "收": "shou", "拾": "shi", "捡": "jian", "浇": "jiao",
            "点": "dian", "熄": "xi", "灭": "mie", "按": "an", "提": "ti", "握": "wo",
            "抓": "zhua", "捏": "nie", "揉": "rou", "搓": "cuo", "撕": "si", "扯": "che",
            "折": "zhe", "还": "hai"}

suffixes = {
    "le": ("了", verbs),
    "guo": ("过", verbs),
    "zhe": ("着", "听看说想讲问叫喊笑哭唱跳玩学做写读抄画拍打洗擦刷扫拖剪切割削煮炒烤蒸炸煎泡烧吃喝咬嚼吞吸吹吐买卖送寄发拿放搬抬举背抱扶推拉拔插装卸拆修建造种养杀砍摘穿脱戴带解绑包盖捂藏找搜寻查算加改换删清扔丢留取交填录印试用花赶追躲跑走爬躺坐站蹲靠停住睡起转翻倒摆挂贴理收拾捡浇点熄灭按提握抓捏揉搓撕扯".replace("\n", "")),
    "diao": ("掉", "停删关扔丢卖换拆拿放脱除烧吃喝用花杀切割剪擦洗刷拔摘减去掉清扫倒断甩抛抹砍消灭拉黑删除清理毁烧毁砸摔撕撕掉关停断切".replace("\n", "")),
    "dao": ("到", "听看说想找拿买收接碰见来回跑走送放用做学得抓遇赶谈聊等梦涨跌累冷掉".replace("\n", "")),
    "wan": ("完", "听看说讲写读吃喝做玩买卖洗用学改修装拆删打扫谈聊查数算填录试爬跑走想等睡哭笑哭吃洗刷拖烧煮做".replace("\n", "")),
    "gei": ("给", "交送发借还卖拿带递寄分留转传讲说写唱读教指".replace("\n", "")),
}
for k in suffixes:
    suf, vs = suffixes[k]
    suffixes[k] = (suf, list(dict.fromkeys(vs)))

# --- load our current words (simplified) from dict.bin + extra.txt ---
d = open(root + r"\data\dict.bin", "rb").read()
syl, wc, bc = struct.unpack_from("<III", d, 4)
pos = 16
sylls = []
for i in range(syl):
    l = d[pos]; pos += 1
    sylls.append(d[pos:pos + l].decode("ascii")); pos += l
t2s = {}
for line in io.open(root + r"\data\t2s.txt", encoding="utf-8"):
    if line.startswith("#") or not line.strip(): continue
    p = line.rstrip("\r\n").split("\t")
    if len(p) >= 2 and len(p[0]) == 1: t2s[p[0]] = p[1][0]
def simp(s): return "".join(t2s.get(c, c) for c in s)
ours = set()
char_freq_syl = {}
for i in range(wc):
    tl = struct.unpack_from("<H", d, pos)[0]; pos += 2
    t = d[pos:pos + 2 * tl].decode("utf-16-le"); pos += 2 * tl
    sc = d[pos]; pos += 1
    ids = struct.unpack_from("<" + "H" * sc, d, pos) if sc else ()
    pos += 2 * sc
    fr = struct.unpack_from("<I", d, pos)[0]; pos += 4
    st = simp(t); ours.add(st)
    if len(st) == 1:
        for id in ids: char_freq_syl[(st, sylls[id])] = char_freq_syl.get((st, sylls[id]), 0) + fr
for line in io.open(root + r"\data\extra.txt", encoding="utf-8"):
    if not line.strip() or line.startswith("#"): continue
    p = line.rstrip("\r\n").split("\t")
    if len(p) >= 2:
        w = simp(p[0].strip()); ours.add(w)
        if len(w) == 1:
            for sy in p[1].split(): char_freq_syl[(w, sy)] = char_freq_syl.get((w, sy), 0) + 10000
# readingrank rank0 preferred
rank0 = {}
for line in io.open(root + r"\data\readingrank.txt", encoding="utf-8"):
    if line.startswith("#") or not line.strip(): continue
    p = line.rstrip("\r\n").split("\t")
    if len(p) >= 3 and p[2] == "0": rank0[p[0]] = p[1]

needed = set(verbs)
for suf, vs in suffixes.values(): needed.update(vs)
needed.discard("")
py = {}
for v in needed:
    if v in OVERRIDE: py[v] = OVERRIDE[v]; continue
    if v in rank0: py[v] = rank0[v]; continue
    cand = [(f, s) for (c, s), f in char_freq_syl.items() if c == v]
    if cand: py[v] = max(cand)[1]

missing = []
unmapped = []
for k, (suf, vs) in suffixes.items():
    for v in vs:
        if v not in py: unmapped.append(v); continue
        if v == suf: continue
        w = v + suf
        if w in ours: continue
        pinyin = py[v] + " " + {"le": "le", "guo": "guo", "zhe": "zhe", "diao": "diao", "dao": "dao", "wan": "wan", "gei": "gei"}[k]
        missing.append((k, v, w, pinyin))
# dedupe by (word,pinyin)
seen = set(); uniq = []
for m in missing:
    key = (m[2], m[3])
    if key in seen: continue
    seen.add(key); uniq.append(m)
missing = uniq
print("verbs", len(verbs), "mapped", len(py), "unmapped", sorted(set(unmapped)))
from collections import Counter
print("generated missing", len(missing), Counter(m[0] for m in missing))
for k, suf in [("le","了"),("guo","过"),("zhe","着"),("diao","掉"),("dao","到"),("wan","完"),("gei","给")]:
    arr = [m for m in missing if m[0] == k]
    print("\n%s %d:" % (k, len(arr)))
    print("  " + " ".join(m[2] + "/" + m[3].replace(" ", "") for m in arr[:150]))
with io.open(r"G:\nysrf-fix-backup\verb_suffix_candidates.tsv", "w", encoding="utf-8") as f:
    for k, v, w, p in missing: f.write(w + "\t" + p + "\t100\n")
print("\nwritten", len(missing))
