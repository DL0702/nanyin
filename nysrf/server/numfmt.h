#pragma once
//
// 候选序号样式：阿拉伯 1 / 中文 二 / 带圈 ② / 罗马 Ⅱ。
//
// 用户要求"预览时能显示 二、②、Ⅱ 等"。序号在候选窗的**布局**与**绘制**里共用同一套
// 代码（candwindow.cpp 的两处 Measure + 一处 DrawTextW），所以只要在这里统一格式化，
// 真实候选窗、演示、设置窗预览都会一起生效。
//
// 由主题字段 numberStyle 选择（见 theme.h），取值：
//   arabic / digit / 1        -> 1 2 3        （默认）
//   chinese / han / 一二三    -> 一 二 三
//   circled / circle / ①②③   -> ① ② ③
//   roman / ⅠⅡⅢ              -> Ⅰ Ⅱ Ⅲ
//
#include <string>

// 中文数字（1..99 足够候选用）
inline std::wstring CandNumberChinese(int n) {
  static const wchar_t* d[] = {L"零", L"一", L"二", L"三", L"四",
                               L"五", L"六", L"七", L"八", L"九"};
  if (n <= 0) return L"零";
  if (n < 10) return d[n];
  if (n == 10) return L"十";
  if (n < 20) return std::wstring(L"十") + d[n - 10];
  if (n < 100) {
    std::wstring s = std::wstring(d[n / 10]) + L"十";
    if (n % 10) s += d[n % 10];
    return s;
  }
  return std::to_wstring(n);
}

// 带圈数字：①..⑳ 在 U+2460 起，㉑..㉟ 在 U+3251 起，超出就退回阿拉伯数字
inline std::wstring CandNumberCircled(int n) {
  if (n >= 1 && n <= 20) {
    wchar_t c[2] = {(wchar_t)(0x2460 + n - 1), 0};
    return c;
  }
  if (n >= 21 && n <= 35) {
    wchar_t c[2] = {(wchar_t)(0x3251 + n - 21), 0};
    return c;
  }
  return std::to_wstring(n);
}

// 罗马数字：Ⅰ..Ⅻ 用单个字符（U+2160 起），更大就用 ASCII 大写
inline std::wstring CandNumberRoman(int n) {
  if (n >= 1 && n <= 12) {
    wchar_t c[2] = {(wchar_t)(0x2160 + n - 1), 0};
    return c;
  }
  if (n <= 0) return L"I";
  static const int v[] = {1000, 900, 500, 400, 100, 90, 50, 40, 10, 9, 5, 4, 1};
  static const wchar_t* s[] = {L"M", L"CM", L"D", L"CD", L"C", L"XC", L"L",
                               L"XL", L"X", L"IX", L"V", L"IV", L"I"};
  std::wstring out;
  for (int i = 0; i < 13 && n > 0; ++i)
    while (n >= v[i]) { out += s[i]; n -= v[i]; }
  return out;
}

inline std::wstring CandNumberText(int n, const std::wstring& style) {
  if (style == L"chinese" || style == L"han" || style == L"一二三")
    return CandNumberChinese(n);
  if (style == L"circled" || style == L"circle" || style == L"①②③")
    return CandNumberCircled(n);
  if (style == L"roman" || style == L"ⅠⅡⅢ" || style == L"i")
    return CandNumberRoman(n);
  return std::to_wstring(n); // arabic / digit / 1 / 其它
}

// 写进定长缓冲，方便沿用原来的 wchar_t num[N] / wcslen(num) 代码
inline void CandNumber(int n, const std::wstring& style, wchar_t* out, size_t cap) {
  if (!out || cap == 0) return;
  std::wstring s = CandNumberText(n, style);
  wcsncpy_s(out, cap, s.c_str(), _TRUNCATE);
}
