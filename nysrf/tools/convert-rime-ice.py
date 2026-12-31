#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""从 rime-ice 词库生成 data/extra.txt 的补充块 —— **只补 dict.bin 里没有的词**。

数据源（唯一可用的一份，实测结论见下）：
    雾凇拼音 rime-ice 的 cn_dicts/base.dict.yaml
    https://github.com/iDvel/rime-ice
    它是 华宇野风 + 清华 THUOCL + 现代汉语常用词表 + 腾讯词向量 的合并去重版，
    已用 opencc 简体化、用 pypinyin 修音，质量高。

数据源对比（都实测过，所以只保留 rime-ice）：
    * rime-ice base.dict.yaml —— ✓ 可用（简体、拼音准）
    * rime-essay 的 essay.txt —— ✗ 繁体为主 + 语料 n-gram 噪声 + 多音字取错
      （实测 一三 -> "yi sa"）；1.5MB 生成物全是垃圾，已删
    * luna_pinyin.dict.yaml —— ✗ 是**字音表**不是词库（4.7 万条几乎全是单字，
      常用词如"我们/你好/中国"都不在里面），本工具不需要
    * 搜狗词库备份 .bin —— ✗ 字符被编码混淆，实测无法解码（"的"的 GBK 出现 0 次），已弃

**为什么必须做差集**（血泪教训）：
    dict.bin 里已有约 15.4 万个词，词频是精心调过的。引擎的 Dict::AddWord 对同名词是
    "取较大词频"，所以把整批 Rime 词直接灌进 extra.txt 会**覆盖已有词的词频**；
    再加上几万个词被压成同一个词频会形成巨大并列块，排序直接崩。
    实测整批灌 74,690 词：e2e FAIL、118 例 118→112、难例 61→58、长句 19→14。
    做差集 + 词频下压后：e2e ALL PASS、118/118、难例 60/61、长句 19→22（48%→55%）。

用法：
    python tools/convert-rime-ice.py --src <base.dict.yaml> --dry-run
    python tools/convert-rime-ice.py --src <base.dict.yaml>          # 写入 data/extra.txt
    python tools/convert-rime-ice.py --src <base.dict.yaml> --threshold 1000
"""
import argparse
import math
import os
import re
import struct

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
DICT = os.path.join(ROOT, 'data', 'dict.bin')
EXTRA = os.path.join(ROOT, 'data', 'extra.txt')
MARK = '# ---- rime-ice 差集补充'


def read_dict_words(path):
    """读 dict.bin 的词集（NYD1 格式，见 server/dict.cpp 的 Load）。"""
    data = open(path, 'rb').read()
    if data[:4] != b'NYD1':
        raise SystemExit('%s 不是 NYD1 词库文件' % path)
    syl_count, word_count, _ = struct.unpack_from('<III', data, 4)
    pos = 16
    for _ in range(syl_count):
        ln = data[pos]
        pos += 1 + ln
    words = set()
    for _ in range(word_count):
        (tl,) = struct.unpack_from('<H', data, pos)
        pos += 2
        words.add(data[pos:pos + tl * 2].decode('utf-16-le'))
        pos += tl * 2
        n = data[pos]
        pos += 1 + n * 2 + 4
    return words


def load_t2s():
    chars, phrases = {}, {}
    p = os.path.join(ROOT, 'data', 't2s.txt')
    if os.path.exists(p):
        for line in open(p, encoding='utf-8'):
            a = line.split()
            if len(a) >= 2 and len(a[0]) == 1:
                chars[a[0]] = a[1]
    p = os.path.join(ROOT, 'data', 't2s_phrases.txt')
    if os.path.exists(p):
        for line in open(p, encoding='utf-8'):
            a = line.split()
            if len(a) >= 2 and len(a[0]) > 1:
                phrases[a[0]] = a[1]
    return chars, phrases


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--src', required=True, help='rime-ice base.dict.yaml 路径')
    ap.add_argument('--threshold', type=int, default=10000, help='最低权重（默认 10000）')
    ap.add_argument('--freq-lo', type=int, default=80)
    ap.add_argument('--freq-hi', type=int, default=600)
    ap.add_argument('--dry-run', action='store_true')
    args = ap.parse_args()

    # 1) 词典现有词集（含 t2s 简体形，避免把词典里的繁体词当成"缺词"再补一遍）
    have = read_dict_words(DICT)
    chars, phrases = load_t2s()

    def simp(t):
        return phrases.get(t) or ''.join(chars.get(c, c) for c in t)

    have_s = set(have) | set(simp(t) for t in have)
    print('词典词集: %d（含简体形）' % len(have_s))

    # 2) rime-ice：取 2-4 字、权重达标、且词典里没有的词
    miss = {}
    in_body = False
    for line in open(args.src, encoding='utf-8', errors='replace'):
        if line.rstrip('\n') == '...':
            in_body = True
            continue
        if not in_body:
            continue
        line = line.rstrip('\n')
        if not line or line.startswith('#'):
            continue
        p = line.split('\t')
        if len(p) < 3:
            continue
        word, py = p[0], p[1]
        try:
            wt = int(p[2])
        except ValueError:
            continue
        if wt < args.threshold:
            continue
        if not (2 <= len(word) <= 4) or not all('\u4e00' <= c <= '\u9fff' for c in word):
            continue
        if word in have_s:
            continue
        syls = py.split()
        if len(syls) != len(word) or not all(re.fullmatch(r'[a-z]+', s) for s in syls):
            continue
        # 词频下压：新词只在"没有更好的候选"时露头，避免挤掉词典里调好的词
        f = int(round(math.log(1.0 + wt) * 100)) - 300
        f = max(args.freq_lo, min(args.freq_hi, f))
        if word not in miss or f > miss[word][1]:
            miss[word] = (' '.join(syls), f)

    out = ['%s\t%s\t%d' % (w, py, f) for w, (py, f) in sorted(miss.items())]
    print('差集补充: %d 条（权重>=%d）' % (len(out), args.threshold))
    if out:
        print('  词频范围 %d ~ %d' % (min(int(r.split('\t')[2]) for r in out),
                                      max(int(r.split('\t')[2]) for r in out)))
        for r in out[:5]:
            print('    %s' % r)
    if args.dry_run:
        print('dry-run，未写盘')
        return

    # 3) 写回 extra.txt（先摘掉旧的同标记块，保证可重复执行）
    s = open(EXTRA, encoding='utf-8').read()
    i = s.find(MARK)
    if i >= 0:
        s = s[:i].rstrip() + '\n'
    with open(EXTRA, 'w', encoding='utf-8', newline='') as fp:
        fp.write(s.rstrip() + '\n\n' + MARK +
                 '（仅补 dict.bin 中不存在的词，权重>=%d，词频下压到 %d-%d）----\n'
                 % (args.threshold, args.freq_lo, args.freq_hi))
        fp.write('\n'.join(out) + '\n')
    print('已写回 %s（%.2f MB）' % (EXTRA, os.path.getsize(EXTRA) / 1048576.0))
    print('提醒：改完要同步到 build\\Release 与 %%ProgramFiles%%\\nysrf，并重启引擎；')
    print('      然后跑 tests/e2e_pipe.py + tests/bench/*.py 确认红线。')


if __name__ == '__main__':
    main()
