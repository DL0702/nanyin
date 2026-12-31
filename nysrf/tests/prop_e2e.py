# 属性设置引擎侧 E2E：繁体输出 / 全角提交 / 新会话默认英文 / 状态栏可见性。
# 用法（先按模式改好注册表并重启 server）：
#   python tests/prop_e2e.py trad        # Traditional=1：kaifa->開發 zhongguo->中國
#   python tests/prop_e2e.py fullwidth   # FullWidth=1：英文 hello+空格 上屏 ｈｅｌｌｏ
#   python tests/prop_e2e.py halfwidth   # FullWidth=0：hello+空格 上屏 hello（回归）
#   python tests/prop_e2e.py endef       # DefaultEnglish=1：新连接首键 english=1
#   python tests/prop_e2e.py nodef       # DefaultEnglish=0：新连接首键 english=0
#   python tests/prop_e2e.py status 0|1  # ACTIVE 后 nysrf_status 可见性是否为期望值
#   python tests/prop_e2e.py indicator    # ImeIndicator=1：Shift 切中英后 toast 应可见
import ctypes
import os
import struct
import sys
import time

PIPE = '\\\\.\\pipe\\nysrf-ipc'
MAGIC = 0x4E595331


def readn(fd, n):
    buf = b''
    while len(buf) < n:
        c = os.read(fd, n - len(buf))
        if not c:
            break
        buf += c
    return buf


def key(fd, vk, down=1, shift=0):
    os.write(fd, struct.pack('<III', MAGIC, 1, 28))
    os.write(fd, struct.pack('<IIBBBB4i', vk, 0, 1 if down else 0, shift, 0, 0, 0, 0, 0, 0))
    hdr = readn(fd, 12)
    _, _, ln = struct.unpack('<III', hdr)
    return readn(fd, ln)


def cands(body):
    cc = struct.unpack_from('<I', body, 12)[0]
    out = []
    off = 280
    for _ in range(min(cc, 9)):
        out.append(body[off:off + 48].decode('utf-16-le').rstrip('\x00'))
        off += 88
    return out


def commit_text(body):
    return body[16:144].decode('utf-16-le').rstrip('\x00')


def english_flag(body):
    return struct.unpack_from('<I', body, 8)[0]


def connect():
    return os.open(PIPE, os.O_RDWR | os.O_BINARY)


def type_word(fd, word):
    first = None
    for ch in word:
        body = key(fd, ord(ch.upper()))
        cs = cands(body)
        if cs:
            first = cs[0]
    return first


def esc(fd):
    key(fd, 0x1B)
    time.sleep(0.05)


def main():
    mode = sys.argv[1] if len(sys.argv) > 1 else ''
    fd = connect()

    if mode == 'trad':
        esc(fd)
        k = type_word(fd, 'kaifa')
        esc(fd)
        z = type_word(fd, 'zhongguo')
        esc(fd)
        print('kaifa first =', k)
        print('zhongguo first =', z)
        ok = (k == '開發') and (z == '中國')
        print('TRAD ' + ('PASS' if ok else 'FAIL'))
        sys.exit(0 if ok else 1)

    if mode in ('fullwidth', 'halfwidth'):
        esc(fd)
        # Shift 独击（down+up 紧跟）切到英文模式
        key(fd, 0x10, 1)
        body = key(fd, 0x10, 0)
        assert english_flag(body) == 1, 'english mode expected after shift'
        for vk in (0x48, 0x45, 0x4C, 0x4C, 0x4F):  # hello
            key(fd, vk)
        body = key(fd, 0x20)  # 空格提交最佳词
        text = commit_text(body)
        esc(fd)
        print('commit =', text)
        want = 'ｈｅｌｌｏ' if mode == 'fullwidth' else 'hello'
        ok = text == want
        print(('FULLWIDTH' if mode == 'fullwidth' else 'HALFWIDTH') +
              (' PASS' if ok else ' FAIL'))
        sys.exit(0 if ok else 1)

    if mode in ('endef', 'nodef'):
        body = key(fd, 0x48)  # h
        en = english_flag(body)
        esc(fd)
        want = 1 if mode == 'endef' else 0
        print('english flag =', en)
        print(('ENDEF ' if mode == 'endef' else 'NODEF ') + ('PASS' if en == want else ' FAIL'))
        sys.exit(0 if en == want else 1)

    if mode == 'status':
        want = int(sys.argv[2])
        # 触发激活通知：状态窗按开关决定显隐
        os.write(fd, struct.pack('<III', MAGIC, 4, 28))
        os.write(fd, struct.pack('<IIBBBB4i', 1, 0, 1, 0, 0, 0, 0, 0, 0, 0))
        readn(fd, 12)
        time.sleep(0.8)
        hwnd = ctypes.windll.user32.FindWindowW('nysrf_status', None)
        vis = bool(hwnd) and bool(ctypes.windll.user32.IsWindowVisible(hwnd))
        print('status visible =', vis)
        print('STATUS ' + ('PASS' if int(vis) == want else 'FAIL'))
        sys.exit(0 if int(vis) == want else 1)

    if mode == 'indicator':
        # 先确保 toast 不可见：等一会儿自然消失
        ctypes.windll.user32.FindWindowW.restype = ctypes.c_void_p
        time.sleep(1.2)
        # Shift 独击 down+up 切中英（触发 UiApply engChanged -> UiFlashMode）
        key(fd, 0x10, 1)
        key(fd, 0x10, 0)
        time.sleep(0.35)
        hwnd = ctypes.windll.user32.FindWindowW('nysrf_toast', None)
        vis = bool(hwnd) and bool(ctypes.windll.user32.IsWindowVisible(hwnd))
        print('toast hwnd =', hwnd, 'visible =', vis)
        print('INDICATOR ' + ('PASS' if vis else 'FAIL'))
        sys.exit(0 if vis else 1)

    print(__doc__)
    sys.exit(1)


if __name__ == '__main__':
    main()
