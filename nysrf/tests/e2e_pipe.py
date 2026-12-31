# E2E 测试：通过命名管道直连运行中的 nysrf_server，验证引擎全链路
# 用法：server 运行中，仓库根目录执行  python tests/e2e_pipe.py
# 用例文件 data/selftest_cases.txt（keys \t 期望词 \t 是否须为首选 0/1）
import struct
import os

MAGIC = 0x4E595331
# 命名管道路径必须正好是 \\.\pipe\nysrf-ipc（两个反斜杠 + 点）。
# 原来这里写成 8 个反斜杠的转义形式，实际得到 \\\\.\\pipe\\nysrf-ipc —— 多了一层，
# 原生 Python 下 os.open 直接 FileNotFoundError（No such file or directory），
# 所以这个自带测试一直跑不起来。用 r'' 原样书写最不容易错。
PIPE = r'\\.\pipe\nysrf-ipc'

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
        cands.append(t + (('/' + c) if c else ''))
        off += 88
    return cands


def type_word(w):
    last = None
    for ch in w:
        vk = 0xDE if ch == "'" else ord(ch.upper())  # 0xDE = VK_OEM_7（撇号分隔）
        last = key(vk)
    return last


# ---- 用例隔离：每个用例都从"全新引擎状态"开始 ----
# 为什么需要：候选排序现在会跟着**使用频次**走（用过的词整层排到最前，次数相同看最近使用），
# 而本测试每敲一个用例都会把词提交进自学习。于是前一个用例会改变后一个用例的排序 ——
# 实测 bj 因此失败（期望的"北京"被别的用过的词挤出 9 个候选位）。
# 这里每个用例前清空 userdict.txt 并重启服务端，让所有用例跑在同一基线上。
import subprocess
import time

SERVER = os.path.join('build', 'Release', 'nysrf_server.exe')
USERDICT = os.path.join('build', 'Release', 'userdict.txt')


def restart_server():
    try:
        open(USERDICT, 'w', encoding='utf-8').close()  # 清空自学习词表
    except OSError:
        pass
    subprocess.run(['taskkill', '/F', '/IM', 'nysrf_server.exe'],
                   capture_output=True)
    time.sleep(0.4)
    subprocess.Popen([SERVER], cwd=os.path.dirname(SERVER) or '.',
                     creationflags=0x00000008)  # DETACHED_PROCESS
    for _ in range(60):  # 等服务端建好管道
        try:
            return os.open(PIPE, os.O_RDWR | os.O_BINARY)
        except OSError:
            time.sleep(0.1)
    raise RuntimeError('nysrf_server 没能在 6 秒内起来')


cases = []
for line in open('data/selftest_cases.txt', encoding='utf-8'):
    line = line.rstrip('\n')
    if not line:
        continue
    k, expect, first = line.split('\t')
    cases.append((k, expect, first == '1'))

fails = 0
for k, expect, need_first in cases:
    fd = restart_server()  # 全新基线
    key(0x1B)  # Esc 清态
    cands = type_word(k)
    joined = ' '.join(cands)
    hit = expect in joined
    first_ok = (not need_first) or (cands and cands[0].split('/')[0] == expect)
    ok = hit and first_ok
    if not ok:
        fails += 1
    print('[%s] %-13s first=%s cands=%s' % (
        'PASS' if ok else 'FAIL', k,
        cands[0].split('/')[0] if cands else '-', joined))
os.close(fd)
print('== ALL PASS ==' if fails == 0 else '== FAIL (%d) ==' % fails)
raise SystemExit(0 if fails == 0 else 1)
