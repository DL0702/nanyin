# -*- coding: utf-8 -*-
# 阶段 0：长句整句基准（40 例）
# 指标：
#   句级准确率 = 首选候选与期望句完全相同（严格，阶段 1 的主指标）
#   前三命中率 = 期望句出现在前三个候选里（宽松，反映"能选到"）
# 说明：用例只挑**写法无歧义**的句子（避开 的/得/地、了/啦 这类两可情况），
#       否则指标本身不公平；确有多种写法的句子不放进这套。
import os, struct, time, sys
MAGIC = 0x4E595331
PIPE = r'\\.\pipe\nysrf-ipc'
def conn(t=2.0):
    t0 = time.time()
    while True:
        try: return os.open(PIPE, os.O_RDWR | os.O_BINARY)
        except OSError:
            if time.time()-t0 > t: raise
            time.sleep(0.05)
def readn(fd, n):
    b = b''
    while len(b) < n:
        c = os.read(fd, n-len(b))
        if not c: break
        b += c
    return b
fd = conn()
def req(t, vk=0):
    os.write(fd, struct.pack('<III', MAGIC, t, 28))
    os.write(fd, struct.pack('<IIBBBB4i', vk, 0, 1, 0, 0, 0, 0, 0, 0, 0))
    _, _, ln = struct.unpack('<III', readn(fd, 12))
    return readn(fd, ln)
def q(s):
    req(1, 0x1B)
    for ch in s:
        if ch != ' ': req(1, ord(ch.upper()))
    b = req(2)
    cc = struct.unpack_from('<I', b, 12)[0]
    return [b[280+i*88:280+i*88+48].decode('utf-16-le').split('\x00')[0] for i in range(min(cc, 9))]

CASES = [
 ('jintiantianqizhenhao',  '今天天气真好'),
 ('womenyiqichifanba',     '我们一起吃饭吧'),
 ('woyaoshangbanle',       '我要上班了'),
 ('mingtianzaoshangjian',  '明天早上见'),
 ('wozhendehenxihuanni',   '我真的很喜欢你'),
 ('zhegedongxiduoshaoqian','这个东西多少钱'),
 ('womenzoule',            '我们走了'),
 ('nichifanlema',          '你吃饭了吗'),
 ('wobuzhidao',            '我不知道'),
 ('nishishui',             '你是谁'),
 ('zuijinzenmeyang',       '最近怎么样'),
 ('haojiubujian',          '好久不见'),
 ('nizaodianxiuxi',        '你早点休息'),
 ('woxianzoule',           '我先走了'),
 ('mingtianyaoxiayu',      '明天要下雨'),
 ('shijianbuzaole',        '时间不早了'),
 ('womashangjiudao',       '我马上就到'),
 ('nizaiganshenme',        '你在干什么'),
 ('wobuzhidaozenmeban',    '我不知道怎么办'),
 ('qingnibangbangwo',      '请你帮帮我'),
 ('zhegeduoshaoqian',      '这个多少钱'),
 ('woqumaidongxi',         '我去买东西'),
 ('tayaolaiwojia',         '他要来我家'),
 ('tianqihenre',           '天气很热'),
 ('wohenxihuanchi',        '我很喜欢吃'),
 ('ni hui lai le ma',      '你回来了吗'),
 ('biewangjidaisan',       '别忘记带伞'),
 ('shoujimeidianle',       '手机没电了'),
 ('wozaikaihui',           '我在开会'),
 ('shaodengyixia',         '稍等一下'),
 ('nihenlihai',            '你好厉害'),
 ('duoshaoqianyijin',      '多少钱一斤'),
 ('jintianwanshangjiaban', '今天晚上加班'),
 ('zhoumoqunawan',         '周末去哪玩'),
 ('womenxiacizailiao',     '我们下次再聊'),
 ('niyaozhuyishenti',      '你要注意身体'),
 ('lushangxiaoxin',        '路上小心'),
 ('daolegeiwodadianhua',   '到了给我打电话'),
 ('womingtianxiuxi',       '我明天休息'),
 ('yiqiqukankanba',        '一起去看看吧'),
]
strict = 0; top3 = 0; bad = []
for s, w in CASES:
    c = q(s)
    if c and c[0] == w: strict += 1
    if w in c[:3]: top3 += 1
    else: bad.append((s, w, c[:4] if c else []))
n = len(CASES)
print('  句级准确率（首选==期望）: %d / %d = %.0f%%' % (strict, n, 100.0*strict/n))
print('  前三命中率              : %d / %d = %.0f%%' % (top3, n, 100.0*top3/n))
print()
print('  未进前三的 %d 例：' % len(bad))
for s, w, c in bad:
    print('    %-24s 期望 %-12s 实际 %s' % (s, w, ' '.join(c)))
os.close(fd)
