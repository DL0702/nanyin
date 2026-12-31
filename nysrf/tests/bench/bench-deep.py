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
        if ch == ',': req(1, 0xBC)
        elif ch != ' ': req(1, ord(ch.upper()))
    b=req(2); cc=struct.unpack_from('<I',b,12)[0]
    return [b[280+i*88:280+i*88+48].decode('utf-16-le').split('\x00')[0] for i in range(min(cc,9))]

print('=== 方向 1：长句整句（6+ 音节，考 BuildSentence 的 DP）===')
LONG = [
 ('jintiantianqizhenhao','今天天气真好'), ('womenyiqichifanba','我们一起吃饭吧'),
 ('woyaoshangbanle','我要上班了'),       ('mingtianzaoshangjian','明天早上见'),
 ('nishuodeshimeicuo','你说的是没错'),   ('wozhendehenxihuanni','我真的很喜欢你'),
 ('zhegedongxiduoshaoqian','这个东西多少钱'), ('womenzoule','我们走了'),
]
for s, w in LONG:
    c = q(s); print('  %-24s -> %-22s %s' % (s, ' '.join(c[:2]), '✓' if c and c[0]==w else ('期望 %s ✗' % w)))

print()
print('=== 方向 2：纠错路径（多键/漏键/相邻键）===')
CORR = [
 ('nihhao','你好'), ('zhongg','中国'), ('beij','北京'), ('wmen','我们'),
 ('xiexe','谢谢'), ('zhongguo','中国'), ('nengbneng','能不能'), ('nihaoa','你好啊'),
 ('woshi','我是'), ('zhongguoo','中国'),
]
for s, w in CORR:
    c = q(s); print('  %-12s -> %-20s %s' % (s, ' '.join(c[:3]), '✓' if c and c[0]==w else ('期望 %s ✗' % w)))

print()
print('=== 方向 3：简拼（首字母缩写）===')
JP = [
 ('bj','北京'), ('sh','上海'), ('zg','中国'), ('wm','我们'), ('gz','工作'),
 ('xx','学习'), ('hy','会议'), ('rq','日期'), ('sj','时间'), ('xq','星期'),
 ('zj','自己'), ('dx','大学'), ('gs','公司'), ('yh','用户'), ('cx','查询'),
]
for s, w in JP:
    c = q(s); print('  %-6s -> %-24s %s' % (s, ' '.join(c[:4]), '✓' if c and w in c else ('期望含 %s ✗' % w)))
os.close(fd)
