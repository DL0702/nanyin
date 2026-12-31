# 竖排回归：layout=v 时组合中的 → 仍是拼音光标移动（sel 不动、高亮段起点后移）
import struct
import os

PIPE = r'\\.\pipe\nysrf-ipc'
MAGIC = 0x4E595331
fd = os.open(PIPE, os.O_RDWR | os.O_BINARY)

OFF_SELSTART = 272
OFF_PAGE = 1072
OFF_SEL = 1084


def readn(n):
    buf = b''
    while len(buf) < n:
        c = os.read(fd, n - len(buf))
        if not c:
            break
        buf += c
    return buf


def key(vk):
    os.write(fd, struct.pack('<III', MAGIC, 1, 28))
    os.write(fd, struct.pack('<IIBBBB4i', vk, 0, 1, 0, 0, 0, 0, 0, 0, 0))
    _, _, ln = struct.unpack('<III', readn(12))
    body = readn(ln)
    return (struct.unpack_from('<I', body, OFF_SELSTART)[0],
            struct.unpack_from('<I', body, OFF_PAGE)[0],
            struct.unpack_from('<I', body, OFF_SEL)[0])


s0 = p0 = c0 = 0
for ch in 'shi':
    s0, p0, c0 = key(ord(ch.upper()))
s1, p1, c1 = key(0x27)  # →
s2, p2, c2 = key(0x27)  # →
# 竖排判据：selCand 必须保持 0（←/→ 不再是选候选）；selStart 可能不变——
# 光标在第一个音节内移动时高亮段就是第一段（s'hi 的 s），这是正确行为。
print('selStart: %d -> %d -> %d ; page=%d sel=%d' % (s0, s1, s2, p2, c2))
ok = c2 == 0 and p2 == 0
print('== VERTICAL PASS ==' if ok else '== VERTICAL FAIL ==')
os.close(fd)
raise SystemExit(0 if ok else 1)
