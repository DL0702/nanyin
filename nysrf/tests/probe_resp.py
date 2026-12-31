# 探针：敲 shi 后按 ↓ 和 →，倒出响应尾部 DWORD，核对 selCand 偏移与方向键行为
import struct
import os

PIPE = r'\\.\pipe\nysrf-ipc'
MAGIC = 0x4E595331
fd = os.open(PIPE, os.O_RDWR | os.O_BINARY)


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
    return readn(ln)


b = None
for ch in 'shi':
    b = key(ord(ch.upper()))
print('body len =', len(b))
print('after shi :', [struct.unpack_from('<I', b, o)[0] for o in range(1072, min(len(b), 1096), 4)])
b = key(0x28)  # VK_DOWN
print('after DOWN:', [struct.unpack_from('<I', b, o)[0] for o in range(1072, min(len(b), 1096), 4)])
b = key(0x27)  # VK_RIGHT
print('after RIGHT:', [struct.unpack_from('<I', b, o)[0] for o in range(1072, min(len(b), 1096), 4)])
os.close(fd)
