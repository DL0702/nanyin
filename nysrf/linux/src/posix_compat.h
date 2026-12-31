// posix_compat.h —— 把 Windows 版引擎里用到的 Win32 API 映射到 POSIX。
//
// Windows 版 engine.cpp / dict.cpp 里用到的平台相关调用只有三类：
//   1. 文件读写        _wfopen / _wtoi / fopen 的宽字符路径
//   2. 编码转换        MultiByteToWideChar / WideCharToMultiByte
//   3. 时间与路径      GetTickCount / GetModuleFileNameW / GetEnvironmentVariableW
// 加这一层之后，原文件几乎不用改就能在 Linux 编过。
#pragma once

#ifdef NYSRF_LINUX

#include <cstdio>
#include <cstdlib>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>
#include <ctime>

// ---- 宽字符文件 ----
// Windows 的 _wfopen 在 Linux 上直接用 UTF-8 路径 fopen 即可（宽串先转 UTF-8）。
FILE* nysrf_wfopen(const wchar_t* path, const wchar_t* mode);

// ---- 编码转换 ----
int nysrf_MultiByteToWideChar(unsigned cp, unsigned long flags, const char* in, int inLen,
                              wchar_t* out, int outLen);
int nysrf_WideCharToMultiByte(unsigned cp, unsigned long flags, const wchar_t* in, int inLen,
                              char* out, int outLen, const char* def, int* usedDefault);
#define MultiByteToWideChar nysrf_MultiByteToWideChar
#define WideCharToMultiByte nysrf_WideCharToMultiByte
#define CP_UTF8 65001u
#define CP_ACP 0u

// ---- 时间 ----
unsigned long NysrfTickCount();
#define GetTickCount NysrfTickCount

// ---- 路径 / 环境变量 ----
// 返回可执行文件所在目录（Linux 下读 /proc/self/exe）
std::wstring NysrfExeDir();
// 取环境变量（宽字符版）
unsigned long NysrfGetEnv(const wchar_t* name, wchar_t* buf, unsigned long n);

// ---- 字符串比较（Windows 版用 _wcsicmp）----
int nysrf_wcsicmp(const wchar_t* a, const wchar_t* b);
#define _wcsicmp nysrf_wcsicmp

// ---- 宽串 <-> UTF-8 ----
std::string NysrfToUtf8(const std::wstring& w);
std::wstring NysrfFromUtf8(const std::string& s);

#endif  // NYSRF_LINUX
