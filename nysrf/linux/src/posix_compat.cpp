// posix_compat.cpp —— posix_compat.h 的实现
#include "posix_compat.h"

#ifdef NYSRF_LINUX

#include <unistd.h>
#include <limits.h>
#include <iconv.h>
#include <cwctype>
#include <sys/stat.h>

// ---------------- 编码转换 ----------------
// Linux 上引擎只需要 UTF-8 <-> wchar_t(UTF-32) 这一种转换；
// 传入 CP_ACP 时也按 UTF-8 处理（Windows 版用 ACP，Linux 侧统一 UTF-8 更简单）。
int nysrf_MultiByteToWideChar(unsigned, unsigned long, const char* in, int inLen,
                              wchar_t* out, int outLen) {
  if (!in) return 0;
  std::string s = inLen > 0 ? std::string(in, inLen) : std::string(in);
  // UTF-8 解码
  std::vector<wchar_t> tmp;
  size_t i = 0;
  while (i < s.size()) {
    unsigned char c = (unsigned char)s[i];
    unsigned int cp = 0;
    int extra = 0;
    if (c < 0x80) { cp = c; }
    else if ((c & 0xE0) == 0xC0) { cp = c & 0x1F; extra = 1; }
    else if ((c & 0xF0) == 0xE0) { cp = c & 0x0F; extra = 2; }
    else if ((c & 0xF8) == 0xF0) { cp = c & 0x07; extra = 3; }
    else { cp = 0xFFFD; }
    for (int k = 1; k <= extra && i + k < s.size(); ++k)
      cp = (cp << 6) | ((unsigned char)s[i + k] & 0x3F);
    i += 1 + (extra ? extra : 0);
    tmp.push_back((wchar_t)cp);
  }
  if (!out || outLen <= 0) return (int)tmp.size() + 1;
  const int n = (int)tmp.size();
  const int m = n < outLen - 1 ? n : outLen - 1;
  for (int k = 0; k < m; ++k) out[k] = tmp[k];
  out[m] = 0;
  return m;
}

int nysrf_WideCharToMultiByte(unsigned, unsigned long, const wchar_t* in, int inLen,
                              char* out, int outLen, const char*, int*) {
  if (!in) return 0;
  const std::wstring w = inLen > 0 ? std::wstring(in, inLen) : std::wstring(in);
  const std::string s = NysrfToUtf8(w);
  if (!out || outLen <= 0) return (int)s.size() + 1;
  const int m = (int)s.size() < outLen - 1 ? (int)s.size() : outLen - 1;
  memcpy(out, s.data(), (size_t)m);
  out[m] = 0;
  return m;
}

// ---------------- 文件 ----------------
FILE* nysrf_wfopen(const wchar_t* path, const wchar_t* mode) {
  if (!path) return nullptr;
  const std::string p = NysrfToUtf8(path);
  const std::string m = NysrfToUtf8(mode);
  return fopen(p.c_str(), m.c_str());
}

// ---------------- 时间 ----------------
unsigned long NysrfTickCount() {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (unsigned long)((unsigned long long)ts.tv_sec * 1000ULL + ts.tv_nsec / 1000000ULL);
}

// ---------------- 路径 / 环境变量 ----------------
std::wstring NysrfExeDir() {
  char buf[PATH_MAX] = {0};
  const ssize_t n = readlink("/proc/self/exe", buf, sizeof(buf) - 1);
  std::string p = (n > 0) ? std::string(buf, (size_t)n) : std::string(".");
  const size_t pos = p.find_last_of('/');
  if (pos != std::string::npos) p = p.substr(0, pos);
  return NysrfFromUtf8(p);
}

unsigned long NysrfGetEnv(const wchar_t* name, wchar_t* buf, unsigned long n) {
  if (!name || !buf || n == 0) return 0;
  const std::string k = NysrfToUtf8(name);
  const char* v = getenv(k.c_str());
  if (!v) return 0;
  const std::wstring w = NysrfFromUtf8(v);
  const unsigned long m = (unsigned long)w.size() < n - 1 ? (unsigned long)w.size() : n - 1;
  for (unsigned long i = 0; i < m; ++i) buf[i] = w[i];
  buf[m] = 0;
  return m;
}

int nysrf_wcsicmp(const wchar_t* a, const wchar_t* b) {
  while (*a && *b) {
    const wint_t ca = towlower((wint_t)*a), cb = towlower((wint_t)*b);
    if (ca != cb) return (int)ca - (int)cb;
    ++a; ++b;
  }
  return (int)(wint_t)*a - (int)(wint_t)*b;
}

// ---------------- 宽串 <-> UTF-8 ----------------
std::string NysrfToUtf8(const std::wstring& w) {
  std::string out;
  out.reserve(w.size() * 3);
  for (wchar_t wc : w) {
    unsigned int c = (unsigned int)wc;
    if (c < 0x80) out.push_back((char)c);
    else if (c < 0x800) {
      out.push_back((char)(0xC0 | (c >> 6)));
      out.push_back((char)(0x80 | (c & 0x3F)));
    } else if (c < 0x10000) {
      out.push_back((char)(0xE0 | (c >> 12)));
      out.push_back((char)(0x80 | ((c >> 6) & 0x3F)));
      out.push_back((char)(0x80 | (c & 0x3F)));
    } else {
      out.push_back((char)(0xF0 | (c >> 18)));
      out.push_back((char)(0x80 | ((c >> 12) & 0x3F)));
      out.push_back((char)(0x80 | ((c >> 6) & 0x3F)));
      out.push_back((char)(0x80 | (c & 0x3F)));
    }
  }
  return out;
}

std::wstring NysrfFromUtf8(const std::string& s) {
  std::wstring out;
  out.reserve(s.size());
  size_t i = 0;
  while (i < s.size()) {
    unsigned char c = (unsigned char)s[i];
    unsigned int cp = 0;
    int extra = 0;
    if (c < 0x80) cp = c;
    else if ((c & 0xE0) == 0xC0) { cp = c & 0x1F; extra = 1; }
    else if ((c & 0xF0) == 0xE0) { cp = c & 0x0F; extra = 2; }
    else if ((c & 0xF8) == 0xF0) { cp = c & 0x07; extra = 3; }
    else { cp = 0xFFFD; }
    for (int k = 1; k <= extra && i + k < s.size(); ++k)
      cp = (cp << 6) | ((unsigned char)s[i + k] & 0x3F);
    i += 1 + (extra ? extra : 0);
    out.push_back((wchar_t)cp);
  }
  return out;
}

#endif  // NYSRF_LINUX
