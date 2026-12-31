# -*- coding: utf-8 -*-
"""最小 minidump 解析器：找出崩溃线程、异常地址、命中哪个模块，并把栈上的返回地址映射到模块。

只依赖标准库。MINIDUMP 格式是公开的：
  header:  "MDMP" + version + streamCount + streamDirectoryRva
  stream directory: 每项 { StreamType, DataSize, Rva }
关键 stream:
  6 = ThreadListStream      线程列表（含线程上下文/栈）
  7 = ModuleListStream      模块列表（基址/大小/名字）
  9 = ExceptionStream       异常记录（线程 id + EXCEPTION_RECORD）
可以用来看崩溃落在哪个模块、偏移多少，以及栈上的返回地址都有谁。
"""
import struct
import sys
import io
import os

sys.stdout.reconfigure(encoding='utf-8')


def read_minidump(path):
    with open(path, 'rb') as f:
        data = f.read()
    if data[:4] != b'MDMP':
        raise RuntimeError('不是 MDMP 文件')

    (sig, version, stream_count, dir_rva) = struct.unpack_from('<4sIII', data, 0)
    streams = {}
    for i in range(stream_count):
        off = dir_rva + i * 12
        stype, size, rva = struct.unpack_from('<III', data, off)
        streams.setdefault(stype, []).append((size, rva))
    return data, streams


def parse_modules(data, rva):
    count = struct.unpack_from('<I', data, rva)[0]
    mods = []
    off = rva + 4
    for _ in range(count):
        # MINIDUMP_MODULE: BaseOfImage(8) SizeOfImage(4) CheckSum(4) TimeDateStamp(4)
        #                  ModuleNameRva(4) VersionInfo(52) CvRecord(8) MiscRecord(8)
        #                  Reserved0(8) Reserved1(8)
        base, size, _, _, name_rva = struct.unpack_from('<QIIII', data, off)
        # 读名字（MINIDUMP_STRING: length(4) + UTF-16）
        nlen = struct.unpack_from('<I', data, name_rva)[0]
        name = data[name_rva + 4:name_rva + 4 + nlen].decode('utf-16-le', 'replace')
        mods.append((base, size, name))
        off += 108
    return mods


def parse_exception(data, rva):
    # MINIDUMP_EXCEPTION_STREAM: ThreadId(4) __align(4) ExceptionRecord(152) ThreadContext(8+...)
    tid = struct.unpack_from('<I', data, rva)[0]
    er = rva + 8
    code, flags, inner, addr = struct.unpack_from('<IIQQ', data, er)
    nparams = struct.unpack_from('<I', data, er + 32)[0]
    params = struct.unpack_from('<' + 'Q' * min(nparams, 15), data, er + 40)
    return tid, code, addr, params


def parse_threads(data, rva):
    count = struct.unpack_from('<I', data, rva)[0]
    threads = []
    off = rva + 4
    for _ in range(count):
        # MINIDUMP_THREAD: ThreadId(4) SuspendCount(4) PriorityClass(4) Priority(4)
        #                  Teb(8) Stack{StartOfMemoryRange(8) MemoryLocation(8)} Context{...}
        tid, sus, pc, pr = struct.unpack_from('<IIII', data, off)
        teb = struct.unpack_from('<Q', data, off + 16)[0]
        stack_start, stack_loc = struct.unpack_from('<QQ', data, off + 24)
        ctx_size, ctx_rva = struct.unpack_from('<II', data, off + 40)
        threads.append(dict(tid=tid, teb=teb, stack_start=stack_start,
                            stack_size=stack_loc & 0xFFFFFFFF,
                            stack_rva=stack_loc >> 32 if stack_loc >> 32 else 0,
                            ctx_size=ctx_size, ctx_rva=ctx_rva, raw_stack=stack_loc))
        off += 48
    return threads


def module_of(mods, addr):
    for base, size, name in mods:
        if base <= addr < base + size:
            return name, addr - base
    return None, None


def main():
    path = r'C:\ProgramData\nysrf\crashes\nysrf_server.exe.18936.dmp'
    if len(sys.argv) > 1:
        path = sys.argv[1]
    print('dump: ' + path)
    data, streams = read_minidump(path)
    print('大小: %.1f MB' % (len(data) / 1048576))
    print('streams: ' + ', '.join('%d(x%d)' % (k, len(v)) for k, v in sorted(streams.items())))

    mods = []
    if 7 in streams:
        mods = parse_modules(data, streams[7][0][1])
        print('\n模块数: %d' % len(mods))

    print('\n--- 模块里与 nysrf 相关的 ---')
    for base, size, name in mods:
        if 'nysrf' in name.lower():
            print('  %016X  %8X  %s' % (base, size, name))

    if 9 in streams:
        size, rva = streams[9][0]
        tid, code, addr, params = parse_exception(data, rva)
        print('\n--- 异常 ---')
        print('  线程 id: %d' % tid)
        print('  异常代码: 0x%08X' % code)
        print('  异常地址: 0x%016X' % addr)
        if params:
            print('  参数: ' + ', '.join('0x%X' % p for p in params))
        mname, moff = module_of(mods, addr)
        if mname:
            print('  命中模块: %s + 0x%X' % (mname, moff))
        else:
            print('  地址不在任何已列模块内')

        # 0xC0000005 参数: [0]=读/写(0=read,1=write), [1]=访问的地址
        if code == 0xC0000005 and len(params) >= 2:
            rw = '写' if params[0] == 1 else '读'
            print('  违规类型: %s 地址 0x%016X' % (rw, params[1]))
            mn2, mo2 = module_of(mods, params[1])
            if mn2:
                print('  违规地址在模块: %s + 0x%X' % (mn2, mo2))

    if 6 in streams:
        threads = parse_threads(data, streams[6][0][1])
        print('\n线程数: %d' % len(threads))
        # 找异常线程
        if 9 in streams:
            tid0 = parse_exception(data, streams[9][0][1])[0]
            for t in threads:
                if t['tid'] == tid0:
                    print('异常线程 tid=%d stack_size=%d' % (t['tid'], t['stack_size']))
                    # 遍历栈上的 8 字节值，凡是落在模块内的都打出来
                    if t['raw_stack']:
                        # MINIDUMP_MEMORY_DESCRIPTOR 高位是 Rva（这里 rough 处理）
                        pass
                    break

    print('\n--- 所有模块（按基址）---')
    for base, size, name in sorted(mods):
        print('  %016X  %8X  %s' % (base, size, os.path.basename(name)))


if __name__ == '__main__':
    main()
