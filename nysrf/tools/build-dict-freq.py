#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""原地修补 data/dict.bin 的词频字段（数据源：jieba 的 dict.txt，349045 条带词频）。

背景：dict.bin 里所有词的 freq 都是 1 —— 词频数据整个丢了。后果是候选排序实际只剩
"字频下限"（charFreq 是字级计数，量级百万；w.freq 本该是词级计数）在起作用：
    * bj 里"北京"被"本家"压到第 251 位（本/家都是超高频字，"京"偏冷）
    * nahan 里"纳罕"压过"呐喊"
    * 简拼池顺序近乎插入序
真实词频能直接分出高下：北京 34488 vs 本家 93；呐喊 697 vs 纳罕 97；国家 79520 vs 公家 239。

为什么要换尺度：charFreq（字级）与词频（词级）量级差三个数量级，直接相加等于只有字频
起作用。这里把 jieba 词频取对数压到与 log(1+charFreq)*12 ≈ 0-174 同量级：
    freq = round(log(1 + jieba_freq) * 100)      # 约 0 ... 1200
北京 → 1045、本家 → 454、中国 → 1177、呐喊 → 655、纳罕 → 458。

繁简：dict.bin 来自 luna_pinyin（繁体），jieba 是简体词表。查词时先试原字，再试
t2s 逐字转换 + t2s_phrases 词组表后的简体形（两个表都读自 data/）。

只改 freq 字段，其余字节原样保留（文件结构见 server/dict.cpp 的 Load）：
    "NYD1" | sylCount u32 | wordCount u32 | bucketCount u32
    syllables: [len u8][len 字节 ASCII] × sylCount
    words:     [textLen u16][textLen*2 字节 UTF-16LE][sylCount u8][sylCount*2 字节 u16][freq u32]
    buckets:   [id u16][start u32][count u32] × bucketCount

用法：
    python tools/build-dict-freq.py --dry-run
    python tools/build-dict-freq.py
"""
import argparse
import math
import os
import shutil
import struct

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
DICT = os.path.join(ROOT, 'data', 'dict.bin')
SCALE = 100.0


def load_t2s():
    chars, phrases = {}, {}
    p = os.path.join(ROOT, 'data', 't2s.txt')
    if os.path.exists(p):
        for line in open(p, encoding='utf-8'):
            parts = line.split()
            if len(parts) >= 2 and len(parts[0]) == 1:
                chars[parts[0]] = parts[1]
    p = os.path.join(ROOT, 'data', 't2s_phrases.txt')
    if os.path.exists(p):
        for line in open(p, encoding='utf-8'):
            parts = line.split()
            if len(parts) >= 2 and len(parts[0]) > 1:
                phrases[parts[0]] = parts[1]
    return chars, phrases


def to_simp(text, chars, phrases):
    if text in phrases:
        return phrases[text]
    return ''.join(chars.get(c, c) for c in text)


def load_jieba():
    import jieba
    path = os.path.join(os.path.dirname(jieba.__file__), 'dict.txt')
    words = {}
    with open(path, encoding='utf-8') as f:
        for line in f:
            p = line.split()
            if len(p) >= 2:
                try:
                    words[p[0]] = int(p[1])
                except ValueError:
                    pass
    return words


def read_dict(path):
    data = open(path, 'rb').read()
    if data[:4] != b'NYD1':
        raise SystemExit('不是 NYD1 词库文件')
    syl_count, word_count, _ = struct.unpack_from('<III', data, 4)
    pos = 16
    syllables = []
    for _ in range(syl_count):
        ln = data[pos]
        pos += 1
        syllables.append(data[pos:pos + ln].decode('ascii', 'replace'))
        pos += ln
    words = []
    for _ in range(word_count):
        (tl,) = struct.unpack_from('<H', data, pos)
        pos += 2
        text = data[pos:pos + tl * 2].decode('utf-16-le')
        pos += tl * 2
        n = data[pos]
        pos += 1
        ids = struct.unpack_from('<%dH' % n, data, pos)
        pos += n * 2
        (freq,) = struct.unpack_from('<I', data, pos)
        words.append({'text': text, 'syls': [syllables[i] for i in ids],
                      'freq': freq, 'off': pos})
        pos += 4
    return data, syllables, words


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--dry-run', action='store_true')
    ap.add_argument('--dict', default=DICT)
    args = ap.parse_args()

    jf = load_jieba()
    chars, phrases = load_t2s()
    print('jieba 词表 %d 条；t2s 逐字 %d、词组 %d' % (len(jf), len(chars), len(phrases)))

    data, syllables, words = read_dict(args.dict)
    print('词库 %s：syllables=%d words=%d' % (args.dict, len(syllables), len(words)))

    buf = bytearray(data)
    changed = miss = 0
    for w in words:
        t = w['text']
        j = jf.get(t)
        if j is None:
            s = to_simp(t, chars, phrases)
            j = jf.get(s, 0)
        newfreq = int(round(math.log(1 + j) * SCALE)) if j > 0 else 0
        if newfreq <= 0:
            miss += 1
        if newfreq != w['freq']:
            struct.pack_into('<I', buf, w['off'], newfreq)
            changed += 1
    print('  重新赋频：改动 %d，jieba 未收录(置 0，退回按字频排) %d' % (changed, miss))

    def freq_of(t):
        j = jf.get(t) or jf.get(to_simp(t, chars, phrases), 0)
        return int(round(math.log(1 + j) * SCALE)) if j > 0 else 0

    print('  抽查：')
    for pair in [('北京', '本家'), ('北京', '北江'), ('呐喊', '纳罕'),
                 ('国家', '公家'), ('人民日报', '人马'), ('中国', '公家')]:
        a, b = pair
        print('    %-6s %5d    vs  %-6s %5d' % (a, freq_of(a), b, freq_of(b)))

    if args.dry_run:
        print('dry-run，未写盘')
        return
    backup = args.dict + '.freq1.bak'
    if not os.path.exists(backup):
        shutil.copy2(args.dict, backup)
        print('  已备份 → %s' % backup)
    assert len(buf) == len(data)
    open(args.dict, 'wb').write(bytes(buf))
    print('  已写回 %s' % args.dict)


if __name__ == '__main__':
    main()
