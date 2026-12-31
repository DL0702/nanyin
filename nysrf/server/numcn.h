#pragma once
//
// 中文数字：音节 -> 数值、数值 -> 中文小写/大写（金融）写法。
// 这些候选都是"查询时算"的，不进词库（和日期/时间那批同类）。
//
// 触发方式（在 Engine::Build 里判断）：整串输入的音节**全部**是数字音节时，
// 比如 yi qian er bai san shi si -> 1234，就给出 1234 / 一千二百三十四 / 壹仟贰佰叁拾肆。
//
#include <string>

// 音节 -> (乘数, 数码)。乘数为 10/100/1000/10000；数码为 0..9。都不是则返回 false。
inline bool CnNumSyllable(const std::wstring& s, long long& mul, long long& dig) {
  struct T {
    const wchar_t* k;
    long long mul, dig;
  };
  static const T t[] = {
      {L"ling", 0, 0},   {L"yi", 0, 1},     {L"er", 0, 2},     {L"liang", 0, 2},
      {L"san", 0, 3},    {L"si", 0, 4},     {L"wu", 0, 5},     {L"liu", 0, 6},
      {L"qi", 0, 7},     {L"ba", 0, 8},     {L"jiu", 0, 9},    {L"shi", 10, 0},
      {L"bai", 100, 0},  {L"qian", 1000, 0}, {L"wan", 10000, 0}};
  for (const T& x : t)
    if (s == x.k) {
      mul = x.mul;
      dig = x.dig;
      return true;
    }
  return false;
}

// 数值 -> 中文。capital=false 小写（一百零五 / 十二 / 一千二百三十四），
// capital=true 大写金融写法（壹佰零伍 / 壹拾贰 / 壹仟贰佰叁拾肆）。
inline std::wstring CnNumToText(long long v, bool capital) {
  static const wchar_t* d0[] = {L"零", L"一", L"二", L"三", L"四",
                                L"五", L"六", L"七", L"八", L"九"};
  static const wchar_t* d1[] = {L"零", L"壹", L"贰", L"叁", L"肆",
                                L"伍", L"陆", L"柒", L"捌", L"玖"};
  static const wchar_t* u0[] = {L"", L"十", L"百", L"千"};
  static const wchar_t* u1[] = {L"", L"拾", L"佰", L"仟"};
  static const wchar_t* g0[] = {L"", L"万", L"亿", L"万亿"};
  static const wchar_t* g1[] = {L"", L"万", L"亿", L"万亿"};
  const wchar_t** d = capital ? d1 : d0;
  const wchar_t** u = capital ? u1 : u0;
  const wchar_t** g = capital ? g1 : g0;
  const wchar_t zero = d[0][0];

  if (v == 0) return d[0];
  if (v < 0) return std::wstring(L"负") + CnNumToText(-v, capital);

  long long groups[4] = {0, 0, 0, 0};
  int gi = 0;
  for (long long x = v; x > 0 && gi < 4; x /= 10000) groups[gi++] = x % 10000;

  std::wstring out;
  for (int k = gi - 1; k >= 0; --k) {
    long long part = groups[k];
    if (part == 0) {
      if (!out.empty() && k > 0 && out.back() != zero) out += d[0];
      continue;
    }
    std::wstring seg;
    for (int p = 3; p >= 0; --p) {
      long long w = 1;
      for (int q = 0; q < p; ++q) w *= 10;
      int digit = (int)((part / w) % 10);
      if (digit == 0) {
        if (!seg.empty() && seg.back() != zero) seg += d[0];
        continue;
      }
      if (digit == 1 && p == 1 && seg.empty() && !capital)
        seg += u[1]; // 十二，而不是一十二
      else {
        seg += d[digit];
        seg += u[p];
      }
    }
    while (!seg.empty() && seg.back() == zero) seg.pop_back();
    if (!out.empty() && part < 1000 && !seg.empty() && seg[0] != zero) out += d[0];
    out += seg;
    out += g[k];
  }
  return out;
}
