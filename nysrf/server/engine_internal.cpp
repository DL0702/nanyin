#include "server/engine_internal.h"
#include <windows.h>
#include <cmath>
#include <cstdio>
#include <cstring>


// 翻页时最多保留的候选总数（10 页）。再往后既没人翻，也白拖慢排序。
const size_t kMaxAll = 90;

// 中文模式下的全角标点。**不依赖是否处于组合中** ——
// 原来这套映射只在"组合中"才生效，于是没在打字时按 `,` 出来的是半角 `,`，
// 也就是"中文模式下打不出中文标点"的根因。返回 nullptr 表示这个键不做转换（直通）。
// 返回字符串而不是单字符：`Shift+-` 要出 `——`（两个破折号）。
// 注意这里**不含 `'`**：它要交替出成对引号，由 OnKey 单独处理。
const wchar_t* ChinesePunct(UINT vk, bool shift) {
  // 中文模式：只保留「中文标点」全角（逗号 分号 句号 问号 感叹号 顿号 括号
  // 书名号 方括号 引号 人民币 破折号 间隔号）；其余符号键输出半角 ASCII。
  // 用户要求：字母和特殊符号在中文模式下显示半角（逗号，分号等除外）。
  switch (vk) {
    case VK_OEM_COMMA:  return shift ? L"《" : L"，";     // ,  <
    case VK_OEM_PERIOD: return shift ? L"》" : L"。";     // .  >
    case VK_OEM_1:      return shift ? L"：" : L"；";     // ;  :
    case VK_OEM_2:      return shift ? L"？" : L"、";     // /  ?   （按惯例 / 出顿号）
    case VK_OEM_4:      return shift ? L"{" : L"【";     // [ -> 中文方括号; { -> 半角
    case VK_OEM_6:      return shift ? L"}" : L"】";     // ] -> 中文方括号; } -> 半角
    case VK_OEM_5:      return shift ? L"｜" : L"、";     // \ -> 、 中文; | -> ｜ 中文（用户要求恢复）
    case VK_OEM_3:      return shift ? L"~" : L"·";      // ` 中文间隔号; ~ 半角
    case VK_OEM_MINUS:  return shift ? L"——" : L"-";     // - 半角; _ -> 中文破折号
    case VK_OEM_PLUS:   return shift ? L"+" : L"=";      // = + 半角
    case '1':           return shift ? L"！" : nullptr;   // ! 中文感叹号
    case '2':           return shift ? L"@" : nullptr;   // @ 半角
    case '3':           return shift ? L"#" : nullptr;   // # 半角
    case '4':           return shift ? L"￥" : nullptr;   // ￥ 中文人民币
    case '5':           return shift ? L"%" : nullptr;   // % 半角
    case '6':           return shift ? L"^" : nullptr;   // ^ 半角
    case '7':           return shift ? L"&" : nullptr;   // & 半角
    case '8':           return shift ? L"*" : nullptr;   // * 半角
    case '9':           return shift ? L"（" : nullptr;   // （ 中文括号
    case '0':           return shift ? L"）" : nullptr;   // ） 中文括号
    default:            return nullptr;
  }
}

// 简->繁输出转换（词组优先，再逐字）。只作用于**候选/上屏出口**，引擎内部状态
// （cur/all、Learn 的 boost 键）保持简体不动 —— boost 表按简体存，出口转换正好两头一致。
std::wstring ToTradSh(const EngineShared* sh, const std::wstring& s) {
  if (!sh || s.empty() || (sh->s2t.empty() && sh->s2tPhrases.empty())) return s;
  std::wstring o;
  o.reserve(s.size());
  size_t i = 0;
  while (i < s.size()) {
    size_t hitLen = 0;
    std::wstring hit;
    const size_t room = s.size() - i;
    const size_t maxL = sh->s2tMaxLen < room ? sh->s2tMaxLen : room;
    for (size_t L = maxL; L >= 2; --L) {
      auto it = sh->s2tPhrases.find(s.substr(i, L));
      if (it != sh->s2tPhrases.end()) {
        hit = it->second;
        hitLen = L;
        break;
      }
    }
    if (hitLen) {
      o += hit;
      i += hitLen;
      continue;
    }
    auto it = sh->s2t.find(s[i]);
    o += (it != sh->s2t.end()) ? it->second : s[i];
    ++i;
  }
  return o;
}

// 出口统一转换：繁体 + 全角（ASCII 0x21-0x7E 平移到全角区，空格变 U+3000；
// 中文标点 ，。等两个模式都不动）。sh == nullptr 表示该出口不转换（英文直通、
// 中文标点、原始字母串等——它们要么已是全角形态，要么转换会破坏语义）。
void XformOut(const EngineShared* sh, std::wstring* s) {
  if (!sh || s->empty()) return;
  if (sh->traditional) *s = ToTradSh(sh, *s);
  if (sh->fullWidth) {
    for (auto& c : *s) {
      if (c == L' ')
        c = 0x3000;
      else if (c >= 0x21 && c <= 0x7E)
        c += 0xFEE0;
    }
  }
}

void CopyCands(NysrfResp* out, const std::vector<Cand>& cands, const EngineShared* sh) {
  out->candCount = 0;
  for (size_t i = 0; i < cands.size() && i < 9; ++i) {
    std::wstring t = cands[i].text;
    XformOut(sh, &t); // 候选显示与"按序号上屏"共用这份文本，转换只在出口做
    wcsncpy_s(out->cand[i].text, t.c_str(), _TRUNCATE);
    // 【输出前剥掉内部标记】<EXACT> / <FUZZY> 参与排序（改动它们会让长句基准从
  // 39/40 掉到 38/40），但绝不能显示给用户 —— 用户看到的应该是空提示或真正的
  // 部件/余下拼音。这里统一在拷进 NysrfResp 时过滤。
  {
    const std::wstring& cm = cands[i].comment;
    const bool internal = (cm.size() >= 2 && cm[0] == L'<' && cm[cm.size() - 1] == L'>');
    out->cand[i].comment[0] = 0;
    if (!internal && !cm.empty())
      wcsncpy_s(out->cand[i].comment, cm.c_str(), _TRUNCATE);
  }
    out->candCount++;
  }
}

void SetCommit(NysrfResp* out, const std::wstring& text, const EngineShared* sh) {
  std::wstring t = text;
  XformOut(sh, &t);
  wcsncpy_s(out->commit, t.c_str(), _TRUNCATE);
  out->composing = FALSE;
}


// 通用的"逐行 word<TAB>数字"读取（英文词表 / 字频表那种），# 开头是注释
size_t ReadTsv(const std::wstring& path, std::vector<std::pair<std::string, uint32_t>>* out) {
  FILE* f = _wfopen(path.c_str(), L"rb");
  if (!f) return 0;
  std::string all;
  char buf[65536];
  size_t n;
  while ((n = fread(buf, 1, sizeof(buf), f)) > 0) all.append(buf, n);
  fclose(f);
  size_t cnt = 0;
  size_t pos = 0;
  while (pos < all.size()) {
    size_t eol = all.find('\n', pos);
    if (eol == std::string::npos) eol = all.size();
    std::string line = all.substr(pos, eol - pos);
    pos = eol + 1;
    if (line.empty() || line[0] == '#') continue;
    size_t tab = line.find('\t');
    if (tab == std::string::npos) continue;
    out->emplace_back(line.substr(0, tab), (uint32_t)atoi(line.c_str() + tab + 1));
    cnt++;
  }
  return cnt;
}

// 读 UTF-8 的 "a<TAB>b" 映射表（繁->简用），# 开头是注释
void ReadMap2(const std::wstring& path, std::unordered_map<std::wstring, std::wstring>* out) {
  FILE* f = _wfopen(path.c_str(), L"rb");
  if (!f) return;
  std::string all;
  char buf[65536];
  size_t n;
  while ((n = fread(buf, 1, sizeof(buf), f)) > 0) all.append(buf, n);
  fclose(f);
  int wlen = MultiByteToWideChar(CP_UTF8, 0, all.data(), (int)all.size(), nullptr, 0);
  std::wstring w(wlen, 0);
  if (wlen > 0) MultiByteToWideChar(CP_UTF8, 0, all.data(), (int)all.size(), &w[0], wlen);
  size_t pos = 0;
  while (pos <= w.size()) {
    size_t eol = w.find(L'\n', pos);
    std::wstring line = w.substr(pos, eol == std::wstring::npos ? std::wstring::npos : eol - pos);
    if (eol == std::wstring::npos) break;
    pos = eol + 1;
    if (line.empty() || line[0] == L'#') continue;
    if (!line.empty() && line.back() == L'\r') line.pop_back(); // CRLF 文件防御：\r 会污染键值
    size_t tab = line.find(L'\t');
    if (tab == std::wstring::npos) continue;
    (*out)[line.substr(0, tab)] = line.substr(tab + 1);
  }
}

// 读 "词<TAB>拼音(空格分隔)<TAB>次数" 形式的词表并加进词典。
// extra.txt（手工补词表）与 userwords.txt（自动学到的词）共用这一份解析。
// learned 非空时把条目也记下来，供回写 userwords.txt 用。返回成功加入的条数。
size_t LoadWordList(const std::wstring& path, Dict* dict,
                    std::vector<std::pair<std::wstring, std::wstring>>* learned) {
  if (!dict) return 0;
  FILE* f = _wfopen(path.c_str(), L"rb");
  if (!f) return 0;
  std::string all;
  char buf[65536];
  size_t n;
  while ((n = fread(buf, 1, sizeof(buf), f)) > 0) all.append(buf, n);
  fclose(f);
  int wlen = MultiByteToWideChar(CP_UTF8, 0, all.data(), (int)all.size(), nullptr, 0);
  std::wstring w(wlen, 0);
  if (wlen > 0) MultiByteToWideChar(CP_UTF8, 0, all.data(), (int)all.size(), &w[0], wlen);
  size_t added = 0;
  size_t pos = 0;
  while (pos <= w.size()) {
    size_t eol = w.find(L'\n', pos);
    if (eol == std::wstring::npos) break;
    std::wstring line = w.substr(pos, eol - pos);
    pos = eol + 1;
    if (line.empty() || line[0] == L'#') continue;
    size_t t1 = line.find(L'\t');
    if (t1 == std::wstring::npos) continue;
    size_t t2 = line.find(L'\t', t1 + 1);
    const std::wstring text = line.substr(0, t1);
    const std::wstring py =
        line.substr(t1 + 1, t2 == std::wstring::npos ? std::wstring::npos : t2 - t1 - 1);
    const uint32_t freq =
        (t2 == std::wstring::npos) ? 10000u : (uint32_t)_wtoi(line.substr(t2 + 1).c_str());
    std::vector<uint16_t> seq;
    bool ok = true;
    size_t p = 0;
    while (p < py.size()) {
      size_t sp = py.find(L' ', p);
      std::wstring sy = py.substr(p, sp == std::wstring::npos ? std::wstring::npos : sp - p);
      if (!sy.empty()) {
        const uint16_t id = dict->SyllableId(sy);
        if (id == 0xFFFF) {
          ok = false;
          break;
        }
        seq.push_back(id);
      }
      if (sp == std::wstring::npos) break;
      p = sp + 1;
    }
    if (!ok || text.empty() || seq.empty()) continue;
    if (dict->AddWord(text, seq, freq)) {
      added++;
      if (learned) learned->emplace_back(text, py);
    }
  }
  return added;
}

// 回写自动词表（词<TAB>拼音<TAB>次数）。次数取 boost，越常用排得越前。
// 【用户可写目录】学习产物（userdict / userwords / 用户 bigram）必须写到这里。
// 原因：装在 Program Files 时引擎以普通用户身份运行、写不进自己所在目录，
// 会导致"这次选了词、下次却记不住"。只读资源（dict.bin/extra.txt/enwords.txt…）仍读引擎目录。
// 用环境变量取 APPDATA，不引入额外头文件/库；取不到就返回空串，调用方退回引擎目录。
std::wstring UserDataDir() {
  static std::wstring dir;
  static bool inited = false;
  if (!inited) {
    inited = true;
    wchar_t ap[1024] = {0};
    if (GetEnvironmentVariableW(L"APPDATA", ap, 1024) > 0 && ap[0]) {
      dir = ap;
      dir += L"\\nysrf";
      CreateDirectoryW(dir.c_str(), nullptr);
    }
  }
  return dir;
}

void SaveUserWords(EngineShared* sh) {
  if (!sh || sh->userWordsPath.empty()) return;
  FILE* f = _wfopen(sh->userWordsPath.c_str(), L"wb");
  if (!f) return;
  std::string out;
  for (auto& kv : sh->learnedWords) {
    char tmp[256];
    int n = WideCharToMultiByte(CP_UTF8, 0, kv.first.c_str(), -1, tmp, sizeof(tmp), nullptr, nullptr);
    if (n <= 0) continue;
    out.append(tmp, n - 1);
    out += '\t';
    n = WideCharToMultiByte(CP_UTF8, 0, kv.second.c_str(), -1, tmp, sizeof(tmp), nullptr, nullptr);
    if (n > 0) out.append(tmp, n - 1);
    uint32_t cnt = 1;
    auto it = sh->boost.find(kv.first);
    if (it != sh->boost.end()) cnt = it->second;
    out += '\t' + std::to_string(cnt) + "\n";
  }
  const char* hdr =
      "# nysrf 自动学到的词（引擎按使用记录写入，手工编辑也可以，格式同 extra.txt）\n"
      "# 词<TAB>拼音(空格分隔)<TAB>次数\n";
  fwrite(hdr, 1, strlen(hdr), f);
  fwrite(out.data(), 1, out.size(), f);
  fclose(f);
}

// 候选里允许出现的字符：CJK 基本区 + CJK 标点 + 全角 + 拉丁字母数字与几个常见符号
// （中英混排的词）。用来滤掉词库源里那批生僻字 —— luna_pinyin 带了不少
// CJK 扩展 A 区（㮶㔹 U+3BB6/U+3528…）和注音符号（ㄕㄚ U+3105…），好词缺失时
// 它们就会顶到候选最前面，看上去就是乱码。
bool IsCommonText(const std::wstring& s) {
  for (wchar_t c : s) {
    if (c >= 0x4E00 && c <= 0x9FFF) continue; // CJK 基本区
    if (c >= 0x3000 && c <= 0x303F) continue; // CJK 标点
    if (c >= 0xFF00 && c <= 0xFFEF) continue; // 全角
    // 以下几段是"数字/字母的其它写法"，用户要求打 er 时候选里要能出「②」、打 yi 出「①」、
    // 打 san 出「③」这类形式。它们本来不在白名单里，所以即使写进 extra.txt 也会被滤掉。
    if (c >= 0x2460 && c <= 0x24FF) continue; // ①..⑳ ⑴..⒇ ⒈..⒛ ⒜..ⓩ ⓫..⓴
    if (c >= 0x3220 && c <= 0x3229) continue; // ㈠..㈩
    if (c >= 0x3251 && c <= 0x325F) continue; // ㉑..㉟
    if (c >= 0x2160 && c <= 0x217F) continue; // 罗马数字 Ⅰ..Ⅻ / ⅰ..ⅻ
    if (c >= 0x2000 && c <= 0x206F) continue; // 通用标点（— … ‘ ’ “ ” 等）
    // 常用符号（按中文名的拼音打：jiantou / aixin / sheshidu / zhengfu / chenghao …）
    if (c >= 0x00A0 && c <= 0x00FF) continue; // 拉丁补充：± × ÷ ° µ 等
    if (c >= 0x2100 && c <= 0x214F) continue; // 字母式符号：℃ ℉ № ™ Ω 等
    if (c >= 0x2190 && c <= 0x21FF) continue; // 箭头 → ← ↑ ↓ ↔ ⇔ 等
    if (c >= 0x2200 && c <= 0x22FF) continue; // 数学运算符 √ ∞ ≈ ≠ ≤ ≥ ∑ ∏ 等
    if (c >= 0x25A0 && c <= 0x25FF) continue; // 几何图形 ● ○ ◆ ◇ ▲ △ ■ □ 等
    if (c >= 0x2600 && c <= 0x26FF) continue; // 杂项符号 ★ ☆ ♥ ☀ ☂ 等
    if (c >= 0x2700 && c <= 0x27BF) continue;  // 装饰符号 ✓ ✔ ✗ ✦ ➔ 等
    // 以下区间原来没放行，导致 ③ Ω © ± 这类符号写进 extra.txt 也被滤掉
    if (c >= 0x00A0 && c <= 0x00FF) continue;  // Latin-1 符号：© ® ± × ÷ § £ ¥ ° ¶ · 等
    if (c >= 0x0370 && c <= 0x03FF) continue;  // 希腊字母：Ω α β π Σ 等
    if (c >= 0x2070 && c <= 0x209F) continue;  // 上标下标：⁰ ¹ ² ⁿ 等
    if (c >= 0x20A0 && c <= 0x20CF) continue;  // 货币符号：€ ₩ ₽ ₹ 等
    if (c >= 0x2150 && c <= 0x218F) continue;  // 数字形式：ⅰ Ⅱ Ⅻ ⅓ 等（罗马数字）
    if (c >= 0x2190 && c <= 0x21FF) continue;  // 箭头：→ ← ↑ ↓ ↔ ⇒ 等
    if (c >= 0x2200 && c <= 0x22FF) continue;  // 数学运算符：∞ ≈ ≠ ≤ ≥ ∑ ∫ √ ∂ 等
    if (c >= 0x2460 && c <= 0x24FF) continue;  // 带圈数字/字母：① ② ⑳ ⒜ 等
    if (c >= 0x25A0 && c <= 0x25FF) continue;  // 几何图形：■ □ ▲ △ ● ○ ◆ ◇ 等
    if (c >= 0x3000 && c <= 0x303F) continue;  // CJK 标点（兜底，前面已有） // 装饰符号 ✓ ✔ ✗ ✘ ✦ ➔ 等
    if (c >= L'0' && c <= L'9') continue;
    if (c >= L'a' && c <= L'z') continue;
    if (c >= L'A' && c <= L'Z') continue;
    if (c == L'-' || c == L'.' || c == L'\'' || c == L' ') continue;
    // 常见 ASCII 符号。原来只放行 0-9/a-z/A-Z 和 - . ' 空格，所以 $ 这类货币符号
    // （如"美元"打 meiyuan）会被滤掉。这里把可打印 ASCII 的其余几段补齐。
    if (c >= 0x21 && c <= 0x2F) continue; // ! " # $ % & ' ( ) * + , - . /
    if (c >= 0x3A && c <= 0x40) continue; // : ; < = > ? @
    if (c >= 0x5B && c <= 0x60) continue; // [ \ ] ^ _ `
    if (c >= 0x7B && c <= 0x7E) continue; // { | } ~
    return false;
  }
  return true;
}

const char* const kQwertyAdj[26] = {
    "qwsz",  "vghn",  "xdfv",  "ersfcx", "wrsd",  "trdgcv", "tyfhvb", "yugjbn",
    "uojk",  "uhknm", "ijolm", "opk",    "njk",   "bhjm",   "ipkl",   "ol",
    "was",   "etdf",  "awedxz", "ryghf", "yihj",  "cfgb",   "qeasd",  "zsdc",
    "tughj", "asx"};

// 模糊音等价对：声母 / 韵母。两侧互为等价。
const wchar_t* const kFuzzyInit[][2] = {
    {L"z", L"zh"}, {L"c", L"ch"}, {L"s", L"sh"}, {L"n", L"l"}, {L"f", L"h"}, {L"l", L"r"},
};
static const wchar_t* const kFuzzyFinal[][2] = {
    {L"an", L"ang"}, {L"en", L"eng"}, {L"in", L"ing"},
    {L"uan", L"uang"}, {L"ian", L"iang"},
};

// 把音节拆成 声母+韵母（声母取最长匹配）。无声母（零声母）返回 false。
bool SplitSyllable(const std::wstring& syl, std::wstring& ini, std::wstring& fin) {
  static const wchar_t* const kInis[] = {L"zh", L"ch", L"sh", L"b", L"p", L"m", L"f",
                                         L"d", L"t", L"n",  L"l", L"g", L"k", L"h",
                                         L"j", L"q", L"x",  L"r", L"z", L"c", L"s",
                                         L"y", L"w"};
  for (const wchar_t* ini2 : kInis) {
    size_t l = wcslen(ini2);
    if (syl.compare(0, l, ini2) == 0 && syl.size() > l) {
      ini = ini2;
      fin = syl.substr(l);
      return true;
    }
  }
  return false;
}

// 模糊音等价韵母表（零声母整韵母也适用）
bool FuzzyFinalOf(const std::wstring& fin, std::wstring& alt) {
  for (auto& pr : kFuzzyFinal) {
    if (fin == pr[0]) { alt = pr[1]; return true; }
    if (fin == pr[1]) { alt = pr[0]; return true; }
  }
  return false;
}

std::wstring FormatNum(double v) {
  if (!_finite(v)) return L"";
  wchar_t buf[64];
  const double r = floor(v);
  if (fabs(v - r) < 1e-9 && fabs(v) < 1e15)
    swprintf_s(buf, L"%.0f", r);
  else
    swprintf_s(buf, L"%.10f", v);
  std::wstring out = buf;
  if (out.find(L'.') != std::wstring::npos) {
    while (!out.empty() && out.back() == L'0') out.pop_back();
    if (!out.empty() && out.back() == L'.') out.pop_back();
  }
  return out;
}
