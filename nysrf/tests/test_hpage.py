# 横排 ←/→ 自动跨页 自动验证：管道直连 server，敲 shi 后连续 →/←，读 pageIndex/selCand
# 用法：python tests/test_hpage.py   （期望输出末尾 == ALL PASS ==）
import struct
import os

PIPE = r'\\.\pipe\nysrf-ipc'
MAGIC = 0x4E595331
fd = os.open(PIPE, os.O_RDWR | os.O_BINARY)

OFF_PAGE = 1072   # NysrfResp.pageIndex
OFF_PAGES = 1076  # pageCount
OFF_TOTAL = 1080  # candTotal
OFF_SEL = 1084    # selCand


def readn(n):
    buf = b''
    while len(buf) < n:
        c = os.read(fd, n - len(buf))
        if not c:
            break
        buf += c
    return buf


def key(vk, down=1):
    os.write(fd, struct.pack('<III', MAGIC, 1, 28))
    os.write(fd, struct.pack('<IIBBBB4i', vk, 0, down, 0, 0, 0, 0, 0, 0, 0))
    _, _, ln = struct.unpack('<III', readn(12))
    body = readn(ln)
    return (struct.unpack_from('<I', body, OFF_PAGE)[0],
            struct.unpack_from('<I', body, OFF_PAGES)[0],
            struct.unpack_from('<I', body, OFF_SEL)[0],
            struct.unpack_from('<I', body, OFF_TOTAL)[0])


def esc():
    key(0x1B)


fails = []

# 1) 敲 shi：多页候选（shi 同音字几百个）
page = pages = sel = total = 0
for ch in 'shi':
    page, pages, sel, total = key(ord(ch.upper()))
print('after shi: page=%d pages=%d sel=%d total=%d' % (page, pages, sel, total))
if pages <= 1:
    print('FAIL: 预期多页候选')
    fails.append('pages')

# 2) 连按 →：第 1..8 下 sel 走 1..8；第 9 下跨到下一页 sel=0
ok = True
for i in range(1, 9):
    page, pages, sel, total = key(0x27)
    if sel != i:
        ok = False
print('right x8: page=%d sel=%d' % (page, sel))
if not ok or sel != 8:
    fails.append('right-sel')
page, pages, sel, total = key(0x27)
print('right x9 (cross): page=%d sel=%d' % (page, sel))
if page != 1 or sel != 0:
    fails.append('cross-fwd')

# 3) ← 回退：从"下一页 sel=0"按 ← 直接回跨到上一页最后一项，再按继续左移
page, pages, sel, total = key(0x25)
print('left (cross back): page=%d sel=%d' % (page, sel))
if page != 0 or sel != 8:
    fails.append('cross-back')
page, pages, sel, total = key(0x25)
print('left (again): page=%d sel=%d' % (page, sel))
if page != 0 or sel != 7:
    fails.append('left-again')

# 4) 边界：在第一页连按 ← 不越界
for i in range(12):
    page, pages, sel, total = key(0x25)
print('left x12 (clamp): page=%d sel=%d' % (page, sel))
if page != 0 or sel != 0:
    fails.append('clamp-left')

# 5) 连按 → 共 30 下：page=30/9 sel=30%9，再在最后一页连按不越界
for i in range(30):
    page, pages, sel, total = key(0x27)
print('right x30: page=%d sel=%d' % (page, sel))
if page != 30 // 9 or sel != 30 % 9:
    fails.append('right30')
for i in range(30):
    page, pages, sel, total = key(0x27)
print('right x60 total: page=%d pages=%d sel=%d' % (page, pages, sel))
if page != 60 // 9 or sel != 60 % 9:
    fails.append('right60')
# 从 page6 sel6 到末页末项还需 2*9+3=21 下；再多按 40 下必须停在 page=pages-1 sel=8
for i in range(40 + 21):
    page, pages, sel, total = key(0x27)
print('right to end (clamp last): page=%d pages=%d sel=%d' % (page, pages, sel))
if page != pages - 1 or sel != 8:
    fails.append('clamp-right')

# 6) Home/End 仍可用（不崩、组合保持）
page, pages, sel, total = key(0x24)  # Home
page, pages, sel, total = key(0x23)  # End
print('home/end ok: page=%d sel=%d' % (page, sel))

esc()
os.close(fd)
print('== ALL PASS ==' if not fails else '== FAIL: %s ==' % fails)
raise SystemExit(0 if not fails else 1)
