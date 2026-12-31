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
BENCH = [
 ('nihao','你好'),('zhongguo','中国'),('beijing','北京'),('shanghai','上海'),('xianzai','现在'),
 ('pengyou','朋友'),('shenme','什么'),('zenme','怎么'),('weishenme','为什么'),('zenmeyang','怎么样'),
 ('duoshao','多少'),('shenghuo','生活'),('yinwei','因为'),('suoyi','所以'),('danshi','但是'),
 ('keyi','可以'),('buyong','不用'),('mingtian','明天'),('zuotian','昨天'),('gongzuo','工作'),
 ('xuexi','学习'),('shengri','生日'),('kuaile','快乐'),('xiexie','谢谢'),('duibuqi','对不起'),
 ('meiguanxi','没关系'),('bange','半个'),('liangge','两个'),('sange','三个'),('fangan','方案'),
 ('woshi','我是'),('xingqi','星期'),('riqi','日期'),('shijian','时间'),('dianhua','电话'),
 ('shouji','手机'),('diannao','电脑'),('gongsi','公司'),('xuexiao','学校'),('yiyuan','医院'),
 ('xiuxi','休息'),('shuijiao','睡觉'),('chifan','吃饭'),('xihuan','喜欢'),('zhidao','知道'),
 ('juede','觉得'),('xuyao','需要'),('yinggai','应该'),('bixu','必须'),('dasuan','打算'),
 ('xiwang','希望'),('baoqian','抱歉'),('ganxie','感谢'),('gaosu','告诉'),('bangzhu','帮助'),
 ('jiejue','解决'),('wenti','问题'),('banfa','办法'),('zhunbei','准备'),('kaishi','开始'),
 ('jieshu','结束'),('jixu','继续'),('tingzhi','停止'),('dengdai','等待'),('xuanze','选择'),
 ('jueding','决定'),('kaolv','考虑'),('zhengming','证明'),('baozheng','保证'),('chenggong','成功'),
 ('shibai','失败'),('nuli','努力'),('jianchi','坚持'),('fazhan','发展'),('bianhua','变化'),
 ('yingxiang','影响'),('guanxi','关系'),('qingkuang','情况'),('tiaojian','条件'),('jihui','机会'),
 ('jingyan','经验'),('zhishi','知识'),('nengli','能力'),('shuiping','水平'),('chengji','成绩'),
 ('kaoshi','考试'),('zuoye','作业'),('laoshi','老师'),('tongxue','同学'),('pengyoumen','朋友们'),
 ('jiaren','家人'),('fumu','父母'),('haizi','孩子'),('xiansheng','先生'),('nvshi','女士'),
 ('duifang','对方'),('ziji','自己'),('dajia','大家'),('women','我们'),('tamen','他们'),
 ('nimen','你们'),('zhege','这个'),('nage','那个'),('shenmeyisi','什么意思'),('youmeiyou','有没有'),
 ('zenmeban','怎么办'),('weishenme','为什么'),('shenmeshihou','什么时候'),('zaina','在哪'),
 ('duoshaotian','多少天'),('jintian','今天'),('xingqitian','星期天'),('yuefen','月份'),
 ('nianfen','年份'),('shangwu','上午'),('xiawu','下午'),('wanshang','晚上'),('zaochen','早晨'),
]
ok = 0; bad = []
for s, w in BENCH:
    c = q(s)
    if c and c[0] == w: ok += 1
    else: bad.append((s, w, c[:4] if c else []))
print('  通过 %d / %d   （%.0f%%）' % (ok, len(BENCH), 100.0*ok/len(BENCH)))
if bad:
    print('  不符 %d 个：' % len(bad))
    for s, w, c in bad: print('    %-14s 期望 %-8s 实际 %s' % (s, w, ' '.join(c)))
os.close(fd)
