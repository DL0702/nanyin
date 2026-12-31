# -*- coding: utf-8 -*-
"""A5：引擎单元测试（细粒度，通过命名管道直连运行中的引擎）。

比 bench 更细：bench 测整句准确率，这里测单项能力是否可用。
管道读写完全照抄 tests/e2e_pipe.py（那份已验证可用）。
用法：先启动 nysrf_server，然后 python tests/unit_engine.py
"""
import os
import struct
import sys

PIPE = r'\\.\pipe\nysrf-ipc'
MAGIC = 0x4E595331

fd = os.open(PIPE, os.O_RDWR | os.O_BINARY)


def readn(n):
    buf = b''
    while len(buf) < n:
        chunk = os.read(fd, n - len(buf))
        if not chunk:
            break
        buf += chunk
    return buf


def key(vk, down=1):
    os.write(fd, struct.pack('<III', MAGIC, 1, 28))
    os.write(fd, struct.pack('<IIBBBB4i', vk, 0, down, 0, 0, 0, 0, 0, 0, 0))
    _, _, ln = struct.unpack('<III', readn(12))
    body = readn(ln)
    cc = struct.unpack_from('<I', body, 12)[0]
    cands = []
    off = 280
    for i in range(min(cc, 9)):
        t = body[off:off + 48].decode('utf-16-le').rstrip('\x00')
        c = body[off + 48:off + 88].decode('utf-16-le').rstrip('\x00')
        cands.append((t, c))
        off += 88
    return cands


def type_word(w):
    last = None
    for ch in w:
        vk = 0xDE if ch == "'" else ord(ch.upper())
        last = key(vk)
    return last or []


CASES = [
    ('基本', 'nihao', lambda cs: cs[0][0] == '你好'),
    ('基本', 'zhongguo', lambda cs: cs[0][0] == '中国'),
    ('基本', 'beijing', lambda cs: cs[0][0] == '北京'),
    ('多字词', 'zhonghua', lambda cs: cs[0][0] == '中华'),
    ('多字词', 'shurufa', lambda cs: cs[0][0] == '输入法'),
    ('长词', 'jisuanji', lambda cs: cs[0][0] == '计算机'),
    ('长词', 'ruanjian', lambda cs: cs[0][0] == '软件'),
    ('简拼', 'bj', lambda cs: cs[0][0] == '北京'),
    ('简拼', 'nh', lambda cs: '你' in cs[0][0]),
    ('模糊音', 'zongguo', lambda cs: cs[0][0] == '中国'),
    ('模糊音', 'jingtian', lambda cs: cs[0][0] == '今天'),
    ('模糊音', 'sanghai', lambda cs: cs[0][0] == '上海'),
    ('快捷输入', 'rq', lambda cs: any('年' in t and '月' in t for t, _ in cs)),
    ('快捷输入', 'sj', lambda cs: any(':' in t or '点' in t for t, _ in cs)),
    ('快捷输入', 'xq', lambda cs: any('星期' in t or '周' in t for t, _ in cs)),
    ('符号大全', 'fh', lambda cs: any(t in ('。', '，', '→', '★', '①') for t, _ in cs)),
    ('英文', 'hello', lambda cs: bool(cs)),
]


def main():
    passed = failed = 0
    for group, keys, check in CASES:
        try:
            key(0x1B)  # 先按 Esc 清掉上一个用例的组合态（否则候选会累积成一串）
            key(0x1B, 0)
            cands = type_word(keys)
            ok = bool(cands) and check(cands)
            if ok:
                passed += 1
                print('[PASS] %-6s %-14s -> %s' % (group, keys, ' '.join(t for t, _ in cands[:4])))
            else:
                failed += 1
                print('[FAIL] %-6s %-14s -> %s' % (group, keys, ' '.join(t for t, _ in cands[:6]) or '(空)'))
        except Exception as e:
            failed += 1
            print('[ERR ] %-6s %-14s  %s' % (group, keys, e))
    print('\n== %d passed, %d failed ==' % (passed, failed))
    return 0 if failed == 0 else 1


if __name__ == '__main__':
    sys.exit(main())
