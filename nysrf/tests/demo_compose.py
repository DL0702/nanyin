# 验证用：通过管道敲 nihao 并保持组合态（触发候选窗渲染），然后退出
import struct
import os
import time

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


for ch in 'nihao':
    key(ord(ch.upper()))
print('typed nihao, composition held open')
# 保持组合态 4 秒供截屏，再 Esc 清掉
time.sleep(10)
key(0x1B)
os.close(fd)
print('done')
