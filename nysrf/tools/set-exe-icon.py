#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""给已生成的 exe 换图标（把 .ico 写进 PE 资源）。

为什么需要：安装包是用 Windows 自带的 IExpress 做的自解压 EXE，而 IExpress 的 SED
**没有设置图标的选项** —— 生成出来的包永远是它自带的通用图标。NSIS/Inno/7-Zip 那类
能直接设图标的打包器这台机器上都没装，所以干脆在打包后**改生成出来的 exe 的资源**。

做法：用 Win32 的 BeginUpdateResource / UpdateResource / EndUpdateResource，
把 ICO 拆成 RT_ICON（每个尺寸一个条目）+ 一个 RT_GROUP_ICON（目录），
然后写进 exe。注意资源名要用**整数 ID**（不是字符串），并且组目录里引用的是
各图标的 **ID**（不是文件偏移）—— 这是 ICO 文件和 PE 资源目录的区别。

语言：同时写 LANG_NEUTRAL / en-US / zh-CN 三份，避免"已有语言条目优先"导致不生效；
并把其它 RT_GROUP_ICON 组删掉，保证 exe 用的是我们这一组。

用法：
    python tools/set-exe-icon.py <目标.exe> <图标.ico>
"""
import ctypes
import ctypes.wintypes as wt
import os
import struct
import sys

RT_ICON = 3
RT_GROUP_ICON = 14
LANGS = (0, 0x0409, 0x0804)

k32 = ctypes.WinDLL('kernel32', use_last_error=True)
k32.BeginUpdateResourceW.restype = wt.HANDLE
k32.BeginUpdateResourceW.argtypes = [wt.LPCWSTR, wt.BOOL]
k32.UpdateResourceW.restype = wt.BOOL
k32.UpdateResourceW.argtypes = [wt.HANDLE, wt.LPCWSTR, wt.LPCWSTR, wt.WORD,
                                ctypes.c_void_p, wt.DWORD]
k32.EndUpdateResourceW.restype = wt.BOOL
k32.EndUpdateResourceW.argtypes = [wt.HANDLE, wt.BOOL]

ENUMPROC = ctypes.WINFUNCTYPE(wt.BOOL, wt.HANDLE, ctypes.c_void_p, ctypes.c_void_p, wt.LPARAM)
k32.EnumResourceNamesW.restype = wt.BOOL
k32.EnumResourceNamesW.argtypes = [wt.HMODULE, ctypes.c_void_p, ENUMPROC, wt.LPARAM]


def as_id(n):
    """整数资源 ID 要当成指针传（MAKEINTRESOURCE）。"""
    return ctypes.cast(ctypes.c_void_p(n), wt.LPCWSTR)


def read_ico(path):
    """返回 [(w, h, colorCount, planes, bpp, data), ...]"""
    raw = open(path, 'rb').read()
    if len(raw) < 6:
        raise SystemExit('ico 太小')
    reserved, ico_type, count = struct.unpack_from('<HHH', raw, 0)
    if reserved != 0 or ico_type != 1:
        raise SystemExit('不是 ICO 文件')
    out = []
    for i in range(count):
        off = 6 + i * 16
        (w, h, colors, _r, planes, bpp, size, dataoff) = struct.unpack_from('<BBBBHHII', raw, off)
        out.append((w or 256, h or 256, colors, planes, bpp, raw[dataoff:dataoff + size]))
    return out


def main():
    if len(sys.argv) < 3:
        raise SystemExit('用法: python tools/set-exe-icon.py <目标.exe> <图标.ico>')
    exe, ico = sys.argv[1], sys.argv[2]
    for p in (exe, ico):
        if not os.path.exists(p):
            raise SystemExit('找不到: ' + p)

    images = read_ico(ico)
    print('  ICO 里有 %d 个尺寸: %s' % (len(images), ', '.join('%dx%d' % (a[0], a[1]) for a in images)))

    # 组装 RT_GROUP_ICON 目录：GRPICONDIR + 每项 14 字节（末字段是图标 ID）
    group = bytearray(struct.pack('<HHH', 0, 1, len(images)))
    for idx, (w, h, colors, planes, bpp, data) in enumerate(images, start=1):
        group += struct.pack('<BBBBHHIH', w if w < 256 else 0, h if h < 256 else 0,
                             colors, 0, planes or 1, bpp or 32, len(data), idx)

    # 备份
    bak = exe + '.iconbak'
    if not os.path.exists(bak):
        import shutil
        shutil.copy2(exe, bak)
        print('  已备份 -> ' + bak)

    hupd = k32.BeginUpdateResourceW(exe, False)
    if not hupd:
        raise SystemExit('BeginUpdateResource 失败 err=%d' % ctypes.get_last_error())
    ok = True
    try:
        # 先删掉别的图标组，保证用的是我们这组
        found = []

        def cb(hmod, typ, name, lparam):
            n = ctypes.cast(name, ctypes.c_void_p).value
            if n and n > 0xFFFF:
                n = ctypes.cast(name, wt.LPCWSTR).value
            found.append(n)
            return True

        k32.EnumResourceNamesW(None, as_id(RT_GROUP_ICON), ENUMPROC(cb), 0)
        for n in found:
            if n != 1:
                for lang in LANGS:
                    k32.UpdateResourceW(hupd, as_id(RT_GROUP_ICON), as_id(n), lang, None, 0)
                print('  删除旧图标组 id=%s' % n)

        for lang in LANGS:
            for idx, (w, h, colors, planes, bpp, data) in enumerate(images, start=1):
                buf = ctypes.create_string_buffer(data, len(data))
                if not k32.UpdateResourceW(hupd, as_id(RT_ICON), as_id(idx), lang,
                                           ctypes.cast(buf, ctypes.c_void_p), len(data)):
                    print('  !! RT_ICON %d lang=0x%X 写入失败 err=%d' % (idx, lang, ctypes.get_last_error()))
                    ok = False
            buf = ctypes.create_string_buffer(bytes(group), len(group))
            if not k32.UpdateResourceW(hupd, as_id(RT_GROUP_ICON), as_id(1), lang,
                                       ctypes.cast(buf, ctypes.c_void_p), len(group)):
                print('  !! RT_GROUP_ICON lang=0x%X 写入失败 err=%d' % (lang, ctypes.get_last_error()))
                ok = False
            else:
                print('  写入图标组 lang=0x%X（%d 个尺寸）' % (lang, len(images)))
    finally:
        if not k32.EndUpdateResourceW(hupd, False if ok else True):
            print('  !! EndUpdateResource 失败 err=%d' % ctypes.get_last_error())

    if ok:
        print('  完成: ' + exe)


if __name__ == '__main__':
    main()
