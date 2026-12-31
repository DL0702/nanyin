# 构建 简->繁 转换表。只下载与打印，**本脚本不写任何文件**——
# 落盘由 shell 重定向完成（写路径由调用方掌控）：
#   python tools/build-s2t.py download                     # 下载 OpenCC 词表到 .tmp/
#   python tools/build-s2t.py chars    > data/s2t.txt
#   python tools/build-s2t.py phrases  > data/s2t_phrases.txt
# 数据来源：OpenCC data/dictionary/STCharacters.txt / STPhrases.txt（简->繁）
#   https://github.com/BYVoid/OpenCC   （Apache License 2.0）
# 格式与 t2s.txt 一致：word<TAB>转换，取每行**第一个**候选。
import os
import sys
import urllib.request


def main() -> None:
    mode = sys.argv[1] if len(sys.argv) > 1 else ''
    if mode == 'download':
        os.makedirs('.tmp', exist_ok=True)
        if not (os.path.exists('.tmp/STCharacters.txt') and os.path.getsize('.tmp/STCharacters.txt') > 0):
            urllib.request.urlretrieve(
                'https://raw.githubusercontent.com/BYVoid/OpenCC/master/data/dictionary/STCharacters.txt',
                '.tmp/STCharacters.txt')
        if not (os.path.exists('.tmp/STPhrases.txt') and os.path.getsize('.tmp/STPhrases.txt') > 0):
            urllib.request.urlretrieve(
                'https://raw.githubusercontent.com/BYVoid/OpenCC/master/data/dictionary/STPhrases.txt',
                '.tmp/STPhrases.txt')
        print('downloaded to .tmp/')
        return
    if mode == 'chars':
        print('# 简->繁 逐字表（OpenCC STCharacters.txt，取每行第一个候选）')
        with open('.tmp/STCharacters.txt', encoding='utf-8') as fin:
            for line in fin:
                parts = line.rstrip('\n').split('\t')
                if len(parts) < 2 or len(parts[0]) != 1:
                    continue
                trad = parts[1].split(' ')[0]
                if len(trad) == 1:
                    print('%s\t%s' % (parts[0], trad))
        return
    if mode == 'phrases':
        print('# 简->繁 词组表（OpenCC STPhrases.txt，取每行第一个候选）')
        with open('.tmp/STPhrases.txt', encoding='utf-8') as fin:
            for line in fin:
                parts = line.rstrip('\n').split('\t')
                if len(parts) < 2 or len(parts[0]) < 2 or not parts[1]:
                    continue
                print('%s\t%s' % (parts[0], parts[1].split(' ')[0]))
        return
    print(__doc__)
    sys.exit(1)


if __name__ == '__main__':
    main()
