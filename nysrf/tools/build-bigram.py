#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""用 jieba 对中文语料分词，统计相邻词对（word bigram），输出 data/bigram.bin。

背景：BuildSentence 是"孤立词频 + 功能词偏置"打分，没有上下文概率，所以分不清
"吃饭吧/吃饭八"。bigram 表提供 P(后词 | 前词)：P(吧|吃饭) 在语料里远高于 P(八|吃饭)，
把它接进整句重建即能靠"相邻搭配"选对字。

数据源：data/corpus/corpus.txt（每行一句）。默认用 jieba 精确模式分词。

二进制格式（词以 UTF-16LE 存，引擎直接以 wstring 查询，避免编码转换）：
    magic "NYBG" (4B)
    u32 wordCount
    u32 recCount   -- 有后继词的词个数
    word table: [u8 len][len*2 字节 UTF-16LE 文本] × wordCount   （索引 = 词 id）
    records:  [u32 w1id][u32 total]         -- w1 总出现次数，total=Σ count，用于 count/total
             [u32 n][(u32 w2id, u32 count) × n]   × recCount

查询语义：P(w2 | w1) = count(w1,w2) / total(w1)；查不到返回 0（引擎据此降级，不劣化）。

用法：
    python tools/build-bigram.py                    # 默认 corpus -> data/bigram.bin
    python tools/build-bigram.py --corpus X.txt --out Y.bin --min-count 2
"""
import argparse
import os

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--corpus", default=os.path.join(ROOT, "data", "corpus", "corpus.txt"))
    ap.add_argument("--out", default=os.path.join(ROOT, "data", "bigram.bin"))
    ap.add_argument("--min-count", type=int, default=2,
                    help="词对出现次数低于该值则丢弃（控体积、滤噪声；默认2）")
    args = ap.parse_args()

    import jieba

    # 第一遍：分词并统计词对
    word = {}          # 词 -> id
    next_id = 0
    pair_count = {}    # (w1id, w2id) -> count
    w1_total = {}      # w1id -> 出现总数
    n_sent = 0
    n_tok = 0
    with open(args.corpus, encoding="utf-8") as f:
        for line in f:
            s = line.strip()
            if not s:
                continue
            toks = [t for t in jieba.cut(s) if t.strip() and not t.strip().isspace()]
            if not toks:
                continue
            ids = []
            for t in toks:
                if t not in word:
                    word[t] = next_id
                    next_id += 1
                ids.append(word[t])
            for i in range(len(ids) - 1):
                a, b = ids[i], ids[i + 1]
                pair_count[(a, b)] = pair_count.get((a, b), 0) + 1
                w1_total[a] = w1_total.get(a, 0) + 1
            n_sent += 1
            n_tok += len(ids)

    # 第二遍：过滤低频词对
    pairs = [(a, b, c) for (a, b), c in pair_count.items() if c >= args.min_count]
    pairs.sort(key=lambda x: x[2], reverse=True)
    # 只写给总出现 >= min_count 的 w1（保证 total >= 词对它；其实 total 是总出现，不受过滤影响）
    valid_w1 = set(w for w, _ in w1_total.items() if w1_total[w] >= args.min_count)
    pairs = [(a, b, c) for (a, b, c) in pairs if a in valid_w1]

    # 词表顺序：按首次出现 id（已稳定）。写前先确保词表 id 就是 word 映射的 id —— 用 word 的 id 即可。
    word_table = [None] * next_id
    for w, wid in word.items():
        word_table[wid] = w
    assert all(x is not None for x in word_table), "word id 必须连续"

    # 按 w1 聚合
    recs = {}  # w1id -> list[(w2id, count)]
    for a, b, c in pairs:
        recs.setdefault(a, []).append((b, c))

    # 写文件
    with open(args.out, "wb") as f:
        f.write(b"NYBG")
        import struct
        f.write(struct.pack("<II", next_id, len(recs)))
        # 词表
        for w in word_table:
            b = w.encode("utf-16-le")
            f.write(struct.pack("<B", len(b)))
            f.write(b)
        # 记录
        for a in sorted(recs.keys()):
            lst = recs[a]
            total = w1_total[a]
            f.write(struct.pack("<II", a, total))
            f.write(struct.pack("<I", len(lst)))
            for b, c in lst:
                f.write(struct.pack("<II", b, c))

    uniq_w = next_id
    print(f"句子 {n_sent}  词条(tokens) {n_tok}  唯一词 {uniq_w}  词对(过滤后) {len(pairs)}  有后继的词 {len(recs)}")
    print(f"输出: {args.out} ({os.path.getsize(args.out)} 字节)")


if __name__ == "__main__":
    main()
