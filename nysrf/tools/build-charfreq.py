#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""从 jieba 词表生成字频表 data/charfreq.txt。

为什么不能用 jieba 里"单字词"的频次直接当字频：单字作为独立词的频次只反映它
单独成词时的用法（来=1、两=1、陆=1），跟汉字的常用度差很远。这里改成
**按词频加权求和**：一个字在所有词里出现，就把那些词的频次累加——常用字
（了/来/里/你/我）会自然排到前面。

输出格式与原 charfreq.txt 一致：每行 "字<TAB>计数"，按计数降序，取前 20000。

用法：
    python tools/build-charfreq.py [--dry-run]
"""
import argparse
import os
from collections import defaultdict

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT = os.path.join(ROOT, 'data', 'charfreq.txt')


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--dry-run', action='store_true')
    args = ap.parse_args()

    import jieba
    path = os.path.join(os.path.dirname(jieba.__file__), 'dict.txt')
    freq = defaultdict(int)
    words = 0
    for line in open(path, encoding='utf-8'):
        p = line.split()
        if len(p) < 2:
            continue
        try:
            f = int(p[1])
        except ValueError:
            continue
        words += 1
        for c in set(p[0]):
            freq[c] += f

    items = sorted(freq.items(), key=lambda kv: -kv[1])[:20000]
    print('jieba 词条 %d，字 %d，输出 %d' % (words, len(freq), len(items)))
    for c in '的了是我你不有在人来到里六老路两陆':
        print('  %s = %d' % (c, freq.get(c, 0)))
    if args.dry_run:
        print('dry-run，未写盘')
        return
    with open(OUT, 'w', encoding='utf-8', newline='\n') as fh:
        for c, v in items:
            fh.write('%s\t%d\n' % (c, v))
    print('已写 %s' % OUT)


if __name__ == '__main__':
    main()
