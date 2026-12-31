#pragma once
//
// 农历 / 24 节气查询（查询时算的动态候选）。
// 算法移植自 npm 包 solarlunar 的 solar2lunar() 与 getTerm()，
// 数据表见 lunar_data.h（同为该包数据，已用两个已知春节自检过）。
//
// 提供：
//   SolarToLunar(y,m,d)  -> 农历年月日（含是否闰月）
//   TermDay(y,n)         -> 该年第 n 个节气（1=小寒 … 24=冬至）的日号
//   TermName(n)          -> 节气名
//   NextTerm(y,m,d,..)   -> 从今天起的下一个节气（含今天本身）
//
#include "server/lunar_data.h"

#include <string>
#include <windows.h>

namespace lunarcal {

using namespace lunardata;

struct LunarDate {
  int year = 0;
  int month = 0;
  int day = 0;
  bool leap = false;
  bool ok() const { return year >= 1900 && month >= 1; }
};

inline int LeapMonth(int y) {
  if (y < 1900 || y > 2100) return 0;
  return (int)(kLunarInfo[y - 1900] & 0xf);
}

inline int LeapDays(int y) {
  if (!LeapMonth(y)) return 0;
  return (kLunarInfo[y - 1900] & 0x10000) ? 30 : 29;
}

inline int MonthDays(int y, int m) {
  if (y < 1900 || y > 2100 || m < 1 || m > 12) return -1;
  return (kLunarInfo[y - 1900] & (0x10000u >> m)) ? 30 : 29;
}

inline int YearDays(int y) {
  if (y < 1900 || y > 2100) return 0;
  int sum = 348;
  for (unsigned bit = 0x8000; bit >= 0x10; bit >>= 1)
    if (kLunarInfo[y - 1900] & bit) ++sum;
  return sum + LeapDays(y);
}

inline bool SolarLeap(int y) { return (y % 4 == 0 && y % 100 != 0) || y % 400 == 0; }

inline int SolarMonthDays(int y, int m) {
  static const int md[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
  if (m < 1 || m > 12) return -1;
  if (m == 2) return SolarLeap(y) ? 29 : 28;
  return md[m - 1];
}

// 该年第 n 个节气的日号（1=小寒 … 24=冬至）。
// 数据：每年 6 个 5 位十六进制块，转成十进制后按 1+2+1+2 切出 4 个日号。
inline int TermDay(int y, int n) {
  if (y < 1900 || y > 2100 || n < 1 || n > 24) return -1;
  const std::wstring t = kTermInfo[y - 1900];
  const int blk = (n - 1) / 4;
  const int seg = (n - 1) % 4;
  if ((size_t)(blk * 5 + 4) >= t.size()) return -1;
  unsigned v = 0;
  for (int j = 0; j < 5; ++j) {
    const wchar_t c = t[blk * 5 + j];
    int d;
    if (c >= L'0' && c <= L'9')
      d = c - L'0';
    else if (c >= L'a' && c <= L'f')
      d = c - L'a' + 10;
    else if (c >= L'A' && c <= L'F')
      d = c - L'A' + 10;
    else
      return -1;
    v = v * 16u + (unsigned)d;
  }
  wchar_t dec[16];
  swprintf_s(dec, L"%u", v);
  const std::wstring ds = dec;
  static const size_t off[4] = {0, 1, 3, 4};
  static const size_t len[4] = {1, 2, 1, 2};
  const size_t o = off[seg];
  if (o >= ds.size()) return 0;
  const std::wstring piece = ds.substr(o, len[seg]);
  return piece.empty() ? 0 : _wtoi(piece.c_str());
}

inline const wchar_t* TermName(int n) {
  if (n < 1 || n > 24) return L"";
  return kTermName[n - 1];
}

// 公历 -> 农历（1900-01-31 起有效）
inline LunarDate SolarToLunar(int y, int m, int d) {
  LunarDate r;
  if (y < 1900 || y > 2100) return r;
  if (y == 1900 && m == 1 && d < 31) return r;
  if (m < 1 || m > 12 || d < 1 || d > SolarMonthDays(y, m)) return r;

  SYSTEMTIME a{};
  a.wYear = 1900;
  a.wMonth = 1;
  a.wDay = 31;
  SYSTEMTIME b{};
  b.wYear = (WORD)y;
  b.wMonth = (WORD)m;
  b.wDay = (WORD)d;
  FILETIME fa{}, fb{};
  if (!SystemTimeToFileTime(&a, &fa) || !SystemTimeToFileTime(&b, &fb)) return r;
  ULARGE_INTEGER ua{}, ub{};
  ua.LowPart = fa.dwLowDateTime;
  ua.HighPart = fa.dwHighDateTime;
  ub.LowPart = fb.dwLowDateTime;
  ub.HighPart = fb.dwHighDateTime;
  long long offset = (long long)((ub.QuadPart - ua.QuadPart) / 864000000000LL);
  if (offset < 0) return r;

  int i = 1900, temp = 0;
  for (; i < 2101 && offset > 0; ++i) {
    temp = YearDays(i);
    offset -= temp;
  }
  if (offset < 0) {
    offset += temp;
    --i;
  }
  const int year = i;
  const int leap = LeapMonth(year);
  bool isLeap = false;
  for (i = 1; i < 13 && offset > 0; ++i) {
    if (leap > 0 && i == leap + 1 && !isLeap) {
      --i;
      isLeap = true;
      temp = LeapDays(year);
    } else {
      temp = MonthDays(year, i);
    }
    if (isLeap && i == leap + 1) isLeap = false;
    offset -= temp;
  }
  if (offset == 0 && leap > 0 && i == leap + 1) {
    if (isLeap)
      isLeap = false;
    else {
      isLeap = true;
      --i;
    }
  }
  if (offset < 0) {
    offset += temp;
    --i;
  }
  r.year = year;
  r.month = i;
  r.day = (int)offset + 1;
  r.leap = isLeap;
  return r;
}

inline std::wstring LunarText(const LunarDate& l) {
  if (!l.ok()) return L"";
  std::wstring s;
  if (l.leap) s += L"闰";
  s += kLunarMonth[l.month - 1];
  s += L"月";
  if (l.day >= 1 && l.day <= 30) s += kLunarDay[l.day];
  return s;
}

inline std::wstring GanZhiYear(int ly) {
  if (ly < 1900 || ly > 2100) return L"";
  const int g = (ly - 4) % 10;
  const int z = (ly - 4) % 12;
  std::wstring s = kGan[(g + 10) % 10];
  s += kZhi[(z + 12) % 12];
  return s;
}

inline std::wstring AnimalOf(int ly) {
  if (ly < 1900 || ly > 2100) return L"";
  return kAnimal[((ly - 4) % 12 + 12) % 12];
}

// 从 (y,m,d) 当天起的下一个节气（若当天就是节气则返回当天）
inline int NextTerm(int y, int m, int d, int& outY, int& outM) {
  for (int yy = y; yy <= 2100; ++yy) {
    for (int n = 1; n <= 24; ++n) {
      const int mm = (n - 1) / 2 + 1; // 小寒/大寒 -> 1 月，立春/雨水 -> 2 月 …
      const int dd = TermDay(yy, n);
      if (dd < 1) continue;
      if (yy < y) continue;
      if (yy == y && (mm < m || (mm == m && dd < d))) continue;
      outY = yy;
      outM = mm;
      return n;
    }
  }
  return 0;
}

} // namespace lunarcal
