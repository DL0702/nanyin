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
        if ch != ' ': req(1, ord(ch.upper()))
    b=req(2); cc=struct.unpack_from('<I',b,12)[0]
    return [b[280+i*88:280+i*88+48].decode('utf-16-le').split('\x00')[0] for i in range(min(cc,9))]
print('=== 一、当场复验上一轮那 3 个 ===')
for s, w in [('xian','先'),('weishenme','为什么'),('xiexie','谢谢')]:
    c = q(s)
    print('  %-11s 首选=%-6s 期望=%-6s %s' % (s, c[0] if c else '-', w, '✓' if c and c[0]==w else '✗'))
print()
print('=== 二、更难的 60 例（3-4 音节短语 / 易切错长串）===')
HARD = [
 ('zhongguoren','中国人'),('beijingdaxue','北京大学'),('qinghuadaxue','清华大学'),
 ('woaini','我爱你'),('woxihuanni','我喜欢你'),('nihaoma','你好吗'),('nizaiganma','你在干吗'),
 ('zenmeshuo','怎么说'),('zenmebana','怎么办啊'),('shenmeshihou','什么时候'),
 ('duoshaoqian','多少钱'),('youmeiyouqian','有没有钱'),('zaina','在哪'),('zainaer','在哪儿'),
 ('zaijian','再见'),('wanan','晚安'),('xinkule','辛苦了'),('bukeqi','不客气'),
 ('qingwen','请问'),('bangmang','帮忙'),('keyima','可以吗'),('haode','好的'),
 ('zhidaole','知道了'),('mingbaile','明白了'),('duibudui','对不对'),('haobuh','好不好'),
 ('yijing','已经'),('haimei','还没'),('zhengzai','正在'),('ganggang','刚刚'),
 ('keshi','可是'),('buguo','不过'),('erqie','而且'),('huozhe','或者'),
 ('suiran','虽然'),('ruguoshuo','如果说'),('jiarushuo','加入说'),('zongeryanzhi','总而言之'),
 ('yibanshuolai','一般说来'),('juligezi','举个例子'),('huashuohuilai','话说回来'),
 ('xiaozhang','校长'),('laowang','老王'),('tongshimen','同事们'),('pengyoumen','朋友们'),
 ('jiarenmen','家人们'),('haizimen','孩子们'),('tongxuemen','同学们'),('laoshimen','老师们'),
 ('gongzuoshang','工作上'),('shenghuozhong','生活中'),('xuexishang','学习上'),
 ('diannaoshang','电脑上'),('shoujishang','手机上'),('wangluoshang','网络上'),
 ('jintiantianqi','今天天气'),('mingtianjian','明天见'),('houhuiyouqi','后会有期'),
 ('duoxie','多谢'),('feichangganxie','非常感谢'),('zhenbucuo','真不错'),
]
ok = 0; bad = []
for s, w in HARD:
    c = q(s)
    if c and c[0] == w: ok += 1
    else: bad.append((s, w, c[:4] if c else []))
print('  通过 %d / %d   （%.0f%%）' % (ok, len(HARD), 100.0*ok/len(HARD)))
if bad:
    print()
    print('  不符 %d 个：' % len(bad))
    for s, w, c in bad:
        print('    %-16s 期望 %-8s 实际 %s' % (s, w, ' '.join(c)))
os.close(fd)
