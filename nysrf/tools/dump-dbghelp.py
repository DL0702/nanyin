# -*- coding: utf-8 -*-
"""用 Windows 自带的 dbghelp.dll 解析 minidump（不需要 windbg）。

关键 API:
    BOOL MiniDumpReadDumpStream(
        PVOID BaseOfDump,
        ULONG StreamNumber,
        PULONG StreamDirectoryRva,
        PVOID* Stream,
        ULONG* StreamSize);

  StreamNumber:
    6 = ThreadListStream
    7 = ModuleListStream
    9 = ExceptionStream

拿到原始字节后，按 MINIDUMP 结构手动解。
"""
import ctypes
import struct
import sys

sys.stdout.reconfigure(encoding='utf-8')

dbghelp = ctypes.WinDLL('dbghelp.dll', use_last_error=True)

# BOOL MiniDumpReadDumpStream(PVOID BaseOfDump, ULONG StreamNumber,
#     PULONG StreamDirectoryRva, PVOID *Stream, ULONG *StreamSize);
dbghelp.MiniDumpReadDumpStream.argtypes = [
    ctypes.c_void_p, ctypes.c_ulong,
    ctypes.POINTER(ctypes.c_ulong), ctypes.POINTER(ctypes.c_void_p),
    ctypes.POINTER(ctypes.c_ulong),
]
dbghelp.MiniDumpReadDumpStream.restype = ctypes.c_int

STREAM_THREAD_LIST = 6
STREAM_MODULE_LIST = 7
STREAM_EXCEPTION = 9


def load(path):
    with open(path, 'rb') as f:
        data = f.read()
    # 对齐分配：dbghelp 需要可读指针
    buf = ctypes.create_string_buffer(data, len(data))
    return data, buf


def read_stream(buf, num):
    """返回 (stream_ptr, stream_size)"""
    rva = ctypes.c_ulong(0)
    ptr = ctypes.c_void_p()
    size = ctypes.c_ulong(0)
    ok = dbghelp.MiniDumpReadDumpStream(
        ctypes.cast(buf, ctypes.c_void_p), num,
        ctypes.byref(rva), ctypes.byref(ptr), ctypes.byref(size))
    if not ok:
        err = ctypes.get_last_error()
        print('  MiniDumpReadDumpStream(%d) 失败 err=%d' % (num, err))
        return None, 0, 0
    return ptr.value, size.value, rva.value


def cstr_at(base, ptr):
    """从 stream 指针处读 MINIDUMP_STRING（length(4) + UTF-16）"""
    # 这里 ptr 指向 MINIDUMP_STRING 的起始（length 字段）
    n = ctypes.c_uint32.from_address(ptr).value
    raw = ctypes.string_at(ptr + 4, n)
    return raw.decode('utf-16-le', 'replace')


def parse(data, buf, path):
    print('dump: ' + path)
    print('大小: %.1f MB' % (len(data) / 1048576))

    # ---- Exception ----
    ptr, size, rva = read_stream(buf, STREAM_EXCEPTION)
    print('\n=== ExceptionStream ===')
    if ptr:
        # MINIDUMP_EXCEPTION_STREAM: ThreadId(4) __align(4) ExceptionRecord(152) ThreadContext(...)
        tid = ctypes.c_uint32.from_address(ptr).value
        # ExceptionRecord at ptr+8: ExceptionCode(4) ExceptionFlags(4)
        #   ExceptionRecord(8) ExceptionAddress(8) NumberParameters(4) ...
        code = ctypes.c_uint32.from_address(ptr + 8).value
        flags = ctypes.c_uint32.from_address(ptr + 12).value
        addr = ctypes.c_uint64.from_address(ptr + 16).value
        nparam = ctypes.c_uint32.from_address(ptr + 24).value
        print('  ThreadId        = %d' % tid)
        print('  ExceptionCode   = 0x%08X' % code)
        print('  ExceptionFlags  = 0x%08X' % flags)
        print('  ExceptionAddress= 0x%016X' % addr)
        print('  NumberParameters= %d' % nparam)
        for i in range(min(nparam, 15)):
            p = ctypes.c_uint64.from_address(ptr + 32 + i * 8).value
            print('    param[%d] = 0x%016X' % (i, p))
    else:
        print('  (no exception stream)')

    # ---- Modules ----
    ptr, size, rva = read_stream(buf, STREAM_MODULE_LIST)
    print('\n=== ModuleListStream ===')
    mods = []
    if ptr:
        count = ctypes.c_uint32.from_address(ptr).value
        print('  count = %d' % count)
        base = ptr + 4
        # MINIDUMP_MODULE: BaseOfImage(8) SizeOfImage(4) CheckSum(4) TimeDateStamp(4)
        #                  ModuleNameRva(4) VersionInfo(52) CvRecord(8) MiscRecord(8)
        #                  Reserved0(8) Reserved1(8)   => 108 bytes
        for i in range(min(count, 200)):
            off = base + i * 108
            mbase = ctypes.c_uint64.from_address(off).value
            msize = ctypes.c_uint32.from_address(off + 8).value
            name_rva = ctypes.c_uint32.from_address(off + 20).value
            try:
                name = cstr_at(data, data.__len__() and 0)  # placeholder
            except Exception:
                name = '?'
            # 名字在 dump 数据的 name_rva 处
            nb = name_rva
            if 0 < nb < len(data) - 4:
                nlen = struct.unpack_from('<I', data, nb)[0]
                nm = data[nb + 4: nb + 4 + min(nlen, 512)].decode('utf-16-le', 'replace')
            else:
                nm = '?'
            mods.append((mbase, msize, nm))
            if i < 12 or 'nysrf' in nm.lower() or 'ntdll' in nm.lower():
                print('  %016X  %8X  %s' % (mbase, msize, nm))
    else:
        print('  (no module stream)')

    # 找异常地址落在哪个模块
    if ptr and mods:
        pass
    return mods


def main():
    path = sys.argv[1] if len(sys.argv) > 1 else r'C:\ProgramData\nysrf\crashes\nysrf_server.exe.8924.dmp'
    data, buf = load(path)
    parse(data, buf, path)


if __name__ == '__main__':
    main()
