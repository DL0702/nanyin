# 打字保持组合态 -> 全屏截图 -> 清理（验证插画皮肤用）
import os
import struct
import subprocess
import sys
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


word = sys.argv[1] if len(sys.argv) > 1 else 'nihao'
out = sys.argv[2] if len(sys.argv) > 2 else os.path.join(os.environ['TEMP'], 'skin_shot.png')

for ch in word:
    key(ord(ch.upper()))
print('typed', word, flush=True)
time.sleep(0.8)

ps = (
    "Add-Type -AssemblyName System.Windows.Forms,System.Drawing; "
    "$b=[System.Windows.Forms.Screen]::PrimaryScreen.Bounds; "
    "$bmp=New-Object System.Drawing.Bitmap $b.Width,$b.Height; "
    "$g=[System.Drawing.Graphics]::FromImage($bmp); "
    "$g.CopyFromScreen(0,0,0,0,$bmp.Size); "
    "$bmp.Save('%s'); Write-Output shot" % out
)
subprocess.run(['powershell', '-NoProfile', '-Command', ps], check=False)
print('saved', out, flush=True)

key(0x1B)  # 清理组合态
os.close(fd)
