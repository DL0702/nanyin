import os, struct, time
MAGIC=0x4E595331; PIPE=r'\\.\pipe\nysrf-ipc'
def conn(t=2.0):
    t0=time.time()
    while True:
        try: return os.open(PIPE, os.O_RDWR|os.O_BINARY)
        except OSError:
            if time.time()-t0>t: raise
            time.sleep(0.05)
def readn(fd,n):
    b=b''
    while len(b)<n:
        c=os.read(fd,n-len(b))
        if not c: break
        b+=c
    return b
fd=conn()
def req(t,vk=0):
    os.write(fd,struct.pack('<III',MAGIC,t,28))
    os.write(fd,struct.pack('<IIBBBB4i',vk,0,1,0,0,0,0,0,0,0))
    _,_,ln=struct.unpack('<III',readn(fd,12)); return readn(fd,ln)
def q(s):
    req(1,0x1B)
    for ch in s:
        if ch == "'": req(1, 0xDE)           # 撇号 = 明确音节边界
        elif ch != ' ': req(1, ord(ch.upper()))
    b=req(2); cc=struct.unpack_from('<I',b,12)[0]
    return [b[280+i*88:280+i*88+48].decode('utf-16-le').split('\x00')[0] for i in range(min(cc,9))]
CASES = [
 ('xian',     "xi'an",     '先/西安'),
 ('bange',    "ban'ge",    '半个'),
 ('liangge',  "liang'ge",  '两个'),
 ('shige',    "shi'ge",    '十个'),
 ('sange',    "san'ge",    '三个'),
 ('huangei',  "huan'gei",  '还给'),
 ('nihao',    "ni'hao",    '你好'),
 ('jintian',  "jin'tian",  '今天'),
 ('fangan',   "fan'gan",   '方案'),
 ('xianshi',  "xian'shi",  '显示'),
]
print('  %-9s %-24s | %-24s' % ('连写', '连写结果(前4)', '明确边界结果(前4)'))
print('  ' + '-'*68)
for cat, exp, want in CASES:
    a = q(cat); b = q(exp)
    mark = lambda c: '✓' if wanted_in(c) else '✗'
    def wanted_in(c):
        return any(x in c for x in want.split('/'))
    print('  %-9s %-24s | %-24s  %s' % (cat, ' '.join(a[:4]), ' '.join(b[:4]), want))
print()
print('  说明：右侧是"明确音节边界"的结果。若右侧出现目标词而左侧没有，就是切分走错（可修）；')
print('        若两侧都没有，那是词库里真没有这个词（要补词）。')
os.close(fd)
