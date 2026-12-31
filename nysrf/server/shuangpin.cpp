// shuangpin.cpp — 双拼展开（小鹤方案）
#include "server/shuangpin.h"

#include <map>

namespace {

// 声母（含 zh/ch/sh）。双拼里声母照原样打。
bool IsInitial1(wchar_t c) {
  return c == L'b' || c == L'p' || c == L'm' || c == L'f' || c == L'd' || c == L't' ||
         c == L'n' || c == L'l' || c == L'g' || c == L'k' || c == L'h' || c == L'j' ||
         c == L'q' || c == L'x' || c == L'r' || c == L'z' || c == L'c' || c == L's' ||
         c == L'y' || c == L'w';
}
bool IsVowel(wchar_t c) {
  return c == L'a' || c == L'e' || c == L'i' || c == L'o' || c == L'u' || c == L'v';
}

// 零声母音节的韵母键：单键 -> 完整韵母
const std::map<wchar_t, const wchar_t*>& ZeroFinal() {
  // 【只能是真正的零声母音节】小鹤双拼里零声母只可能是
  //   a o e / ai(d) ei(w) ao(c) ou(z) / an(j) en(f) ang(h) eng(g) er(r)
  // 原来把 i u v x p n q m b l k s t y 也塞进来了（那些是**韵母键**），
  // 于是删到只剩一个 s 时会被展开成 iong —— 用户看到 "iong" 就是这个。
  static const std::map<wchar_t, const wchar_t*> m = {
      {L'a', L"a"},   {L'o', L"o"},   {L'e', L"e"},   {L'd', L"ai"},
      {L'w', L"ei"},  {L'c', L"ao"},  {L'z', L"ou"},  {L'j', L"an"},
      {L'f', L"en"},  {L'h', L"ang"}, {L'g', L"eng"}, {L'r', L"er"},
  };
  return m;
}

// 韵母键（跟在声母后面）：单键 -> 完整韵母
const std::map<wchar_t, const wchar_t*>& FinalKey() {
  static const std::map<wchar_t, const wchar_t*> m = {
      {L'a', L"a"},   {L'o', L"uo"},  {L'e', L"e"},   {L'i', L"i"},   {L'u', L"u"},
      {L'v', L"v"},   {L'd', L"ai"},  {L'w', L"ei"},  {L'c', L"ao"},  {L'z', L"ou"},
      {L'j', L"an"},  {L'f', L"en"},  {L'h', L"ang"}, {L'g', L"eng"}, {L'r', L"uan"},
      {L'x', L"ia"},  {L'p', L"ie"},  {L'n', L"iao"}, {L'q', L"iu"},  {L'm', L"ian"},
      {L'b', L"in"},  {L'l', L"iang"},{L'k', L"ing"}, {L's', L"ong"}, {L't', L"ue"},
      {L'y', L"un"},
  };
  return m;
}

// 韵母键对应的完整韵母；o 有歧义（uo / o），由调用方的声母决定
std::wstring FinalOf(wchar_t key, bool afterInitial) {
  if (key == L'o') return afterInitial ? L"uo" : L"o";
  const auto& tbl = afterInitial ? FinalKey() : ZeroFinal();
  auto it = tbl.find(key);
  if (it == tbl.end()) return std::wstring();
  return it->second;
}

} // namespace

std::wstring ExpandShuangpin(const std::wstring& sp, int scheme) {
  (void)scheme; // 目前只有小鹤
  std::wstring in;
  for (wchar_t c : sp) {
    if (c == L'\'') continue; // 分隔符丢掉，展开后按音节连续拼接
    if (c >= L'A' && c <= L'Z') c = (wchar_t)(c + 32);
    in += c;
  }

  // 取「韵母键」对应的完整韵母；notEmpty 表示该键是合法韵母键
  auto fin = [](wchar_t k) -> std::wstring {
    const auto& m = FinalKey();
    auto it = m.find(k);
    return it == m.end() ? std::wstring() : std::wstring(it->second);
  };
  // 零声母韵母键
  auto zfin = [](wchar_t k) -> std::wstring {
    const auto& m = ZeroFinal();
    auto it = m.find(k);
    return it == m.end() ? std::wstring() : std::wstring(it->second);
  };
  // 声母（含小鹤的 zh/ch/sh 映射键 v/i/u）
  auto initialOf = [](wchar_t c) -> std::wstring {
    switch (c) {
      case L'v': return L"zh";
      case L'i': return L"ch";
      case L'u': return L"sh";
      default: break;
    }
    if (IsInitial1(c)) return std::wstring(1, c);
    return std::wstring();
  };

  std::wstring out;
  size_t i = 0;
  while (i < in.size()) {
    const wchar_t c0 = in[i];

    // ① 声母（含 v/i/u 三个小鹤映射键）
    const std::wstring ini = initialOf(c0);
    if (!ini.empty() && !(IsVowel(c0) && i + 1 >= in.size())) {
      // 声母后面必须跟一个韵母键
      if (i + 1 < in.size()) {
        const std::wstring f = fin(in[i + 1]);
        if (!f.empty()) {
          out += ini;
          out += f;
          i += 2;
          continue;
        }
      }
      // 声母后面没有合法韵母键：按零声母韵母处理（如单独的 i / u / v）
      const std::wstring zf = zfin(c0);
      if (!zf.empty()) {
        out += zf;
        ++i;
        continue;
      }
      out += c0;
      ++i;
      continue;
    }

    // ② 零声母（a/o/e 等单键，或 ai/ao/an… 的键）
    if (IsVowel(c0)) {
      const std::wstring zf = zfin(c0);
      out += zf.empty() ? std::wstring(1, c0) : zf;
      ++i;
      continue;
    }

    // ③ 其它字母：当作零声母韵母键
    const std::wstring zf = zfin(c0);
    if (!zf.empty()) {
      out += zf;
      ++i;
      continue;
    }
    out += c0; // 未知键，原样保留
    ++i;
  }
  return out;
}


