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
def q(py):
    req(1,0x1B)
    for ch in py:
        if ch != ' ': req(1, ord(ch.upper()))
    b=req(2); cc=struct.unpack_from('<I',b,12)[0]
    return [b[280+i*88:280+i*88+48].decode('utf-16-le').split('\x00')[0] for i in range(min(cc,9))]

CATS = [
 ('动词+给', [('送给','song gei'),('交给','jiao gei'),('还给','huan gei'),('借给','jie gei'),('递给','di gei'),('发给','fa gei')]),
 ('动词+上/下/出/入/起/开', [('关上','guan shang'),('放下','fang xia'),('坐下','zuo xia'),('拿出','na chu'),('走出','zou chu'),('进入','jin ru'),('起来','qi lai'),('打开','da kai')]),
 ('口语短语', [('不是吧','bu shi ba'),('怎么办','zen me ban'),('为什么','wei shen me'),('没关系','mei guan xi'),('没问题','mei wen ti'),('不好意思','bu hao yi si'),('差不多','cha bu duo'),('说不定','shuo bu ding'),('算了','suan le')]),
 ('现代常用', [('扫码','sao ma'),('充电','chong dian'),('快递','kuai di'),('外卖','wai mai'),('网课','wang ke'),('视频','shi pin'),('微信','wei xin'),('支付','zhi fu'),('下载','xia zai'),('上传','shang chuan'),('截图','jie tu'),('复制','fu zhi'),('粘贴','zhan tie'),('搜索','sou suo'),('登录','deng lu'),('注册','zhu ce'),('密码','mi ma'),('账号','zhang hao')]),
 ('时间', [('今天','jin tian'),('明天','ming tian'),('昨天','zuo tian'),('上午','shang wu'),('下午','xia wu'),('晚上','wan shang'),('现在','xian zai'),('以后','yi hou'),('以前','yi qian'),('有时候','you shi hou')]),
 ('连词副词', [('然后','ran hou'),('但是','dan shi'),('因为','yin wei'),('所以','suo yi'),('而且','er qie'),('不过','bu guo'),('如果','ru guo'),('虽然','sui ran'),('已经','yi jing'),('正在','zheng zai'),('一直','yi zhi'),('突然','tu ran')]),
 ('数量', [('一下','yi xia'),('一些','yi xie'),('一点儿','yi dian er'),('两个','liang ge'),('三个','san ge'),('几个','ji ge'),('多少','duo shao'),('最后','zui hou'),('其他','qi ta')]),
 ('常用动词', [('觉得','jue de'),('需要','xu yao'),('应该','ying gai'),('可以','ke yi'),('必须','bi xu'),('打算','da suan'),('希望','xi wang'),('抱歉','bao qian'),('感谢','gan xie'),('告诉','gao su')]),
 ('生活', [('电话','dian hua'),('手机','shou ji'),('电脑','dian nao'),('家里','jia li'),('公司','gong si'),('学校','xue xiao'),('医院','yi yuan'),('休息','xiu xi'),('睡觉','shui jiao'),('吃饭','chi fan')]),
]
miss = []
for cat, items in CATS:
    print('  【%s】' % cat)
    row = []
    for w, py in items:
        c = q(py)
        ok = w in c
        if not ok: miss.append((w, py, cat))
        row.append('%s%s' % (w, '' if ok else '✗'))
    for i in range(0, len(row), 7):
        print('    ' + '  '.join(row[i:i+7]))
print()
if miss:
    print('  缺失 %d 个：' % len(miss))
    for w, py, cat in miss:
        print('    %-8s %-14s  【%s】' % (w, py, cat))
else:
    print('  没有缺失 ✓')
os.close(fd)
