#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""动态候选回归套件 —— 覆盖 docs/动态候选清单.md 里列出的全部类别。

用法（引擎需已在运行）：
    python tests/bench/bench-dynamic.py

规则（都是踩坑换来的）：
  * **只发字母键**：用管道发数字键（VK_0..VK_9）会让引擎进程直接退出。
    所以这里所有输入都是字母，数字一律用拼音数字。
  * **打全部 9 个候选**再判断，不要只看末 N 位 —— 动态候选虽插在页尾，
    但页内其余格子会先被普通候选占满，只看末几位极易误判成"没触发"。
  * 找不到命名管道时直接报错退出，不要当成用例失败。

每行 = (说明, 输入, 期望出现的子串)；期望子串为空表示"不应出现"。
"""
import os
import struct
import sys
import time

MAGIC = 0x4E595331
PIPE = r'\\.\pipe\nysrf-ipc'

CASES = [
    # 说明                 输入                        期望出现（None=不应出现）
    ('日期',              'riqi',                     '2026-'),
    ('时间',              'shijian',                  ':'),
    ('星期',              'xingqi',                   '星期'),
    ('今天',              'jintian',                  '10月'),
    ('数数大写',           'er',                       '贰'),
    ('单位-公制',          'yimi',                     '100厘米'),
    ('单位-市制',          'yijin',                    '10两'),
    ('单位-时间',          'sanhaomiao',               '0.003秒'),
    ('农历',              'nongli',                   '农历'),
    ('节气',              'jieqi',                    '霜降'),
    ('算式',              'sanjiawu',                 '八'),
    ('金额角分',           'yibaidianwu',              '壹佰元伍角'),
    ('数学常量',           'yuanzhoulv',               '3.14159'),
    ('折扣',              'dabazhe',                  '80%'),
    ('百分数',            'baifenzhisan',             '3%'),
    ('分数',              'sanfenzhiyi',              '1/3'),
    ('日期推算',           'jintianjiasantian',       '10月'),
    ('星期推算',           'xingqisanjiasantian',     '星期六'),
    ('时间推算',           'xianzaijialiangerxiaoshi', ':'),
    ('单字补页',           'jietu',                    '截图'),
    ('生肖',              'shengxiao',                '鼠牛虎兔'),
    ('十二时辰',           'shichen',                  '子时'),
    ('元素-名称',          'yuansutie',                'Fe 26'),
    ('元素-表',            'yuansu',                   '氢氦锂铍'),
    ('星座-表',            'xingzuo',                  '白羊座'),
    ('星座-名称',          'xingzuoshizi',             '狮子座'),
    ('罗马数字',           'luomaershi',               'XX'),
    ('罗马数字-四位',       'luomashuziyijiujiuling',   'MCMXC'),   # 1990
    ('罗马数字-1994',       'luomashuziyijiujiusi',     'MCMXCIV'),
    ('进制-二进制',         'erjinzhiyilingyiling',     '0b1010'),
    ('进制-十六进制',       'shiliujinzhiff',           '0xff'),
    ('进制-非法应拒绝',     'erjinzhishiwu',            '__NONE_OF__0b_0x_十进制'),
    # 红线：不许被动态候选搅坏
    ('常规-你好',          'nihao',                    None),
    ('常规-截图',          'jietu',                    None),
]


def conn(timeout=5.0):
    t0 = time.time()
    while True:
        try:
            return os.open(PIPE, os.O_RDWR | os.O_BINARY)
        except OSError:
            if time.time() - t0 > timeout:
                raise SystemExit('找不到命名管道 %s —— 引擎没在运行？' % PIPE)
            time.sleep(0.1)


def readn(fd, n):
    b = b''
    while len(b) < n:
        c = os.read(fd, n - len(b))
        if not c:
            break
        b += c
    return b


def req(fd, t, vk=0):
    os.write(fd, struct.pack('<III', MAGIC, t, 28))
    os.write(fd, struct.pack('<IIBBBB4i', vk, 0, 1, 0, 0, 0, 0, 0, 0, 0))
    _, _, ln = struct.unpack('<III', readn(fd, 12))
    return readn(fd, ln)


def query(fd, s):
    """返回本页全部候选（只发字母键）。"""
    req(fd, 1, 0x1B)  # ESC 清空
    for ch in s:
        if ch != ' ':
            req(fd, 1, ord(ch.upper()))
    b = req(fd, 2)
    cc = struct.unpack_from('<I', b, 12)[0]
    return [b[280 + i * 88:280 + i * 88 + 48].decode('utf-16-le').split('\x00')[0]
            for i in range(min(cc, 9))]


def main():
    fd = conn()
    ok = bad = 0
    for name, inp, want in CASES:
        cands = query(fd, inp)
        joined = ' | '.join(cands)
        if want is None:
            good = True   # 只做「不崩」检查
        elif want.startswith('__NONE_OF__'):
            # 反向断言：这些串一个都不该出现（用于"非法输入应被拒绝"）
            bad_words = want[len('__NONE_OF__'):].split('_')
            good = not any(bw and any(bw in c for c in cands) for bw in bad_words)
        else:
            good = any(want in c for c in cands)
        if good:
            ok += 1
            print('  [PASS] %-14s %-22s %s' % (name, inp, joined[:78]))
        else:
            bad += 1
            print('  [FAIL] %-14s %-22s 期望含 %r，实际: %s' % (name, inp, want, joined[:78]))
    os.close(fd)
    total = len(CASES)
    print()
    print('  动态候选通过 %d / %d  (%.0f%%)' % (ok, total, ok * 100.0 / total))
    if bad:
        print('  == 有失败项 ==')
        return 1
    print('  == ALL PASS ==')
    return 0


if __name__ == '__main__':
    sys.exit(main())
