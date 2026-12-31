#include "server/engine.h"
#include "server/engine_internal.h"
#include "server/shuangpin.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <unordered_map>
#include <unordered_set>
#ifdef _WIN32
#include <atomic>
#endif

void Engine::MixQuery(const std::wstring& s, std::vector<Cand>& out) const {
  if (!sh || !sh->dict.Loaded() || s.empty()) return;

  // 1) 切原子：能构成合法音节的贪心取最长，否则取 1 个字符并标记"这是缩写"
  std::vector<std::wstring> atoms;
  size_t pos = 0;
  bool hasAbbrev = false;
  while (pos < s.size()) {
    if (s[pos] == L'\'') {
      ++pos;
      continue;
    }
    size_t len = s.size() - pos;
    if (len > 6) len = 6;
    size_t found = 0;
    for (; len >= 1; --len) {
      if (sh->dict.SyllableId(s.substr(pos, len)) != 0xFFFF) {
        found = len;
        break;
      }
    }
    if (!found) {
      found = 1; // 不是合法音节：当缩写处理
      hasAbbrev = true;
    }
    atoms.push_back(s.substr(pos, found));
    pos += found;
  }
  if (!hasAbbrev || atoms.empty() || atoms.size() > 8) return;

  // 2) 每个原子能落到哪些音节上（前缀匹配）。按首字母倒排，避免每次扫全部音节。
  std::vector<std::vector<uint16_t>> sets(atoms.size());
  size_t combos = 1;
  for (size_t i = 0; i < atoms.size(); ++i) {
    sh->dict.SyllablesWithPrefix(atoms[i], sets[i]);
    if (sets[i].empty()) return;
    std::sort(sets[i].begin(), sets[i].end(), [&](uint16_t a, uint16_t b) {
      return sh->dict.SyllableWeight(a) > sh->dict.SyllableWeight(b);
    });
    combos *= sets[i].size();
  }
  // 组合超限时丢掉低频音节，保住常用读音，而不是整段放弃。
  while (combos > 2000) {
    size_t widest = 0;
    for (size_t i = 1; i < sets.size(); ++i)
      if (sets[i].size() > sets[widest].size()) widest = i;
    if (sets[widest].size() <= 1) return;
    sets[widest].pop_back();
    combos = 1;
    for (const auto& sset : sets) combos *= sset.size();
  }

  // 3) 笛卡尔积：每个组合当成"完整音节序列"查询，先攒 (词, 余下拼音)，
  //    最后统一按词分排序 —— 组合枚举顺序与常用度无关（za 排在 zo 前不代表
  //    za 开头的词频更高）。
  std::vector<uint16_t> seq(atoms.size());
  std::vector<size_t> pick(atoms.size(), 0);
  std::vector<std::pair<uint32_t, std::wstring>> acc; // (词 idx, 余下拼音)
  for (;;) {
    for (size_t i = 0; i < atoms.size(); ++i) seq[i] = sets[i][pick[i]];
    std::vector<uint32_t> v;
    sh->dict.QueryExact(seq, v); // 正好这么长（中国、做过、能不能）
    for (uint32_t idx : v) acc.push_back({idx, L""});
    v.clear();
    sh->dict.QueryPrefix(seq, 20, v); // 更长的词（中国银行）—— 联想
    for (uint32_t idx : v) {
      const DictWord& w = sh->dict.Word(idx);
      if (w.syls.size() <= seq.size()) continue; // 精确匹配上面已给
      std::wstring rest;
      for (size_t k = seq.size(); k < w.syls.size(); ++k) {
        if (!rest.empty()) rest += L"'";
        rest += sh->dict.SyllableText(w.syls[k]);
      }
      acc.push_back({idx, rest});
    }
    size_t i = 0;
    for (; i < atoms.size(); ++i) {
      if (++pick[i] < sets[i].size()) break;
      pick[i] = 0;
    }
    if (i == atoms.size()) break;
  }

  // 4) 词分排序 → 转简体 → 滤生僻 → 按文本去重 → 限量。去重必须用简体文本：
  //    Build 尾部的全局去重同样发生在 ToSimp 之后，两边口径一致，
  //    "與/与"这类繁简同形才不会各占一个名额。
  std::stable_sort(acc.begin(), acc.end(),
                   [&](const std::pair<uint32_t, std::wstring>& a,
                       const std::pair<uint32_t, std::wstring>& b) {
                     return WordScore(a.first) > WordScore(b.first);
                   });
  std::unordered_set<std::wstring> seen;
  for (const auto& c : out) seen.insert(c.text);
  for (const auto& e : acc) {
    std::wstring t = sh->dict.SimpText(e.first);
    if (t.empty()) t = ToSimp(sh->dict.Word(e.first).text);
    if (!IsCommonText(t)) continue;
    if (!seen.insert(t).second) continue;
    out.push_back({std::move(t), e.second});
    if (out.size() >= kMaxAll) break;
  }
}

void Engine::BuildEnglish(NysrfResp* out) {
  wcsncpy_s(out->comp, raw.c_str(), _TRUNCATE);
  out->selStart = 0;
  out->selEnd = (DWORD)raw.size();
  out->composing = TRUE;

  all.clear();
  if (sh && !raw.empty()) {
    std::string p; // 前缀一律用小写比对，大小写只影响提交时的首字母
    bool ascii = true;
    for (wchar_t c : raw) {
      if (c >= L'a' && c <= L'z')
        p += (char)c;
      else if (c >= L'A' && c <= L'Z')
        p += (char)(c - L'A' + 'a');
      else {
        ascii = false;
        break;
      }
    }
    if (ascii && p.size() <= 24) {
      for (const auto& kv : sh->enWords) {
        if (kv.first.size() >= p.size() && kv.first.compare(0, p.size(), p) == 0) {
          all.emplace_back(Cand{std::wstring(kv.first.begin(), kv.first.end()), L""});
          if (all.size() >= kMaxAll) break;
        }
      }
    }
  }
  // 原样输入作为**最后一个**候选。
  // 用户反馈：英文模式打 h 时候选全是单词（have/he/his…），没有单独字母 h，
  // 想直接打裸字母只能取消输入。放末尾既可选到（按 9），又不影响既有行为 ——
  // 空格仍采纳最佳单词、首字母大写/全大写照旧（放第一位会让 HEL+空格 只出 HEL 而非 HELP）。
  // 原样输入插到**第一页的最后一个格子**（kPageSize-1）。
  // 用户反馈：英文模式打 h 时候选全是单词（have/he/his…），没有单独字母 h，想打裸字母只能取消。
  // 两个坑都踩过了：
  //   ① 一开始放第一位 —— test-enmode 里"HEL + 空格 -> HELP"挂了（空格变成采纳 HEL 而非最佳词）；
  //   ② 接着改成追加到 all 末尾 —— all 有 90 条（10 页），h 直接掉到第 10 页，第一页看不见。
  // 插到第 9 位：第一页仍是词表匹配，最后一位是原样输入，按 9 即可原样上屏。
  // 原样输入一律放在第一位（用户要求：打 h 时第一个就是 h）。
  // 早前只对全小写生效，是因为担心引擎对 Shift/大写的转换有问题；那个问题已经查明并修好
  //（EnCase 把已经大写的首字母又减 32，'C'->'#'、'H'->'('），所以现在大小写输入都放第一。
  if (!raw.empty()) {
    // 词表里可能已经有同一个词（enWords 里就有 admin），原来只检查前 kPageSize 个，
    // 命中就跳过 —— 结果 admin 停在它的词频位置（第 5），用户打 admin 看不到它在第一个。
    // 现在改为：先删掉已有的，再插到最前，保证"原样输入"永远第一。
    for (auto it = all.begin(); it != all.end(); ++it) {
      if (it->text == raw) {
        all.erase(it);
        break;
      }
    }
    all.insert(all.begin(), Cand{raw, L""});
  }
  SlicePage(out);
}

void Engine::CorrectRaw(std::vector<Cand>& out) {
  std::wstring base;
  for (wchar_t c : raw)
    if (c != L'\'' && c >= L'a' && c <= L'z') base += c;
  if (base.size() < 3 || base.size() > 12) return;
  // 变体 + 可信度级别。级别人为定义在下方排序处（换位 0 < 漏键 1 < 邻键替换 2）。
  const int kSevTranspose = 0, kSevDrop = 1, kSevAdjacent = 2;
  std::vector<std::pair<std::wstring, int>> vars;
  for (size_t i = 0; i < base.size(); ++i) {
    const char* adj = kQwertyAdj[base[i] - 'a'];
    for (; *adj; ++adj) {
      std::wstring v = base;
      v[i] = (wchar_t)(L'a' + (*adj - 'a'));
      vars.push_back({v, kSevAdjacent});
    }
  }
  for (size_t i = 0; i + 1 < base.size(); ++i) {
    std::wstring v = base;
    std::swap(v[i], v[i + 1]);
    vars.push_back({v, kSevTranspose});
  }
  for (size_t i = 0; i < base.size(); ++i) {
    std::wstring v = base;
    v.erase(i, 1);
    if (v.size() >= 2) vars.push_back({v, kSevDrop});
  }
  // 漏击（少打一个键）容错：在每个位置插入 a-z。xiexe→xiexie=谢谢 这类"缺一个 i"的
  // 笔误，删除变体够不到，必须靠插入。与多击删除同档可信（同是"多/少一个键"）。
  for (size_t i = 0; i <= base.size(); ++i) {
    for (int cc = 0; cc < 26; ++cc) {
      std::wstring v = base;
      v.insert(i, 1, (wchar_t)(L'a' + cc));
      if (v.size() <= 12) vars.push_back({v, kSevDrop});
    }
  }
  // 输入自身的切分（未纠错）作为基准：只在它**切削干净**时才可信。
  // 依据是"改动的音节数越少越可信"：mihao 本身就干净地切成 mi+hao（2 音节），
  // 那么 m->n 的 nihao（仍是 2 音节）比删掉 h 的 miao（塌成 1 音节）更可能是笔误。
  // 实测：没有这一项时，miao 变体（漏键，级别更高）把妙法/妙处/庙号…全倒出来，
  // 9 个名额占满，真正的你好（来自 m->n 变体）被挤出候选。
  size_t knownSyl = 0;
  {
    std::vector<uint16_t> s0;
    std::string t0;
    Segment(base, s0, t0);
    if (t0.empty()) knownSyl = s0.size(); // 切不干净就不设基准（如 nihhao 的 hhao）
  }
  std::vector<std::pair<uint32_t, int>> hits; // (词索引, 解释它的最好级别)
  std::unordered_set<std::wstring> seenVar;
  std::unordered_map<std::wstring, std::pair<std::vector<uint16_t>, std::string>> segCache;
  for (auto& p : vars) {
    if (!seenVar.insert(p.first).second) continue;
    std::vector<uint16_t> seq;
    std::string tail;
    auto cit = segCache.find(p.first);
    if (cit != segCache.end()) {
      seq = cit->second.first;
      tail = cit->second.second;
    } else {
      Segment(p.first, seq, tail);
      segCache.emplace(p.first, std::make_pair(seq, tail));
    }
    if (seq.empty() || !tail.empty()) continue; // 只收完整切分，残尾变体会倒出整桶高频词
    const int sylPenalty = (knownSyl && seq.size() != knownSyl) ? 10 : 0;
    const int rank = sylPenalty + p.second;
    std::vector<uint32_t> vi;
    sh->dict.QueryExact(seq, vi);
    std::vector<uint32_t> vp;
    sh->dict.QueryPrefix(seq, 20, vp);
    for (uint32_t idx : vi) hits.push_back({idx, rank});
    for (uint32_t idx : vp) hits.push_back({idx, rank});
  }
  // 同一个词被多个变体命中时，保留**级别最好**的那个解释
  std::sort(hits.begin(), hits.end(),
            [](const std::pair<uint32_t, int>& a, const std::pair<uint32_t, int>& b) {
              if (a.first != b.first) return a.first < b.first;
              return a.second < b.second;
            });
  hits.erase(std::unique(hits.begin(), hits.end(),
                         [](const std::pair<uint32_t, int>& a, const std::pair<uint32_t, int>& b) {
                           return a.first == b.first;
                         }),
             hits.end());
  // 排序：**先按变体可信度，再按词分**（原来只按词分，见下）。
  // 级别：换位(0) < 漏键(1) < 邻键替换(2)。
  // 为什么必须分级别：原来三种变体的结果混在一起只按 WordScore 排 —— 于是一个
  // "邻键替换"撞上的高频词会压过"漏键"得到的意图词。实测（干净词表）：nihhao 的首选
  // 是"击败"而不是"你好" —— 你好来自"漏掉多余的 h"-> nihao 这个变体，击败来自某个
  // 邻键替换变体但词频更高。前两类（多打/顺序错）最常见也最可信，理应优先。
  std::stable_sort(hits.begin(), hits.end(),
                   [&](const std::pair<uint32_t, int>& a, const std::pair<uint32_t, int>& b) {
                     if (a.second != b.second) return a.second < b.second;
                     return WordScore(a.first) > WordScore(b.first);
                   });
  std::unordered_set<std::wstring> seenOut;
  for (auto& c : out) seenOut.insert(c.text);
  for (auto& h : hits) {
    uint32_t idx = h.first;
    std::wstring t = sh->dict.SimpText(idx);
    if (t.size() < 2 || !IsCommonText(t)) continue;
    if (!seenOut.insert(t).second) continue;
    out.push_back({t, L""});
    if (out.size() >= 6) break;
  }
}

namespace {

struct VCalc {
  const std::wstring& s;
  size_t i = 0;
  bool ok = true;
  explicit VCalc(const std::wstring& t) : s(t) {}

  void Skip() { while (i < s.size() && (s[i] == L' ' || s[i] == L'\t')) ++i; }
  bool Eat(wchar_t c) { Skip(); if (i < s.size() && s[i] == c) { ++i; return true; } return false; }

  double ParseExpr() {
    double v = ParseTerm();
    for (;;) {
      Skip();
      if (Eat(L'+')) v += ParseTerm();
      else if (Eat(L'-')) v -= ParseTerm();
      else break;
    }
    return v;
  }
  double ParseTerm() {
    double v = ParsePow();
    for (;;) {
      Skip();
      if (Eat(L'*')) v *= ParsePow();
      else if (Eat(L'/')) { double d = ParsePow(); if (d == 0.0) { ok = false; return 0; } v /= d; }
      else if (Eat(L'%')) { double d = ParsePow(); if (d == 0.0) { ok = false; return 0; } v = fmod(v, d); }
      else break;
    }
    return v;
  }
  double ParsePow() {
    double v = ParseUnary();
    if (Eat(L'^')) v = pow(v, ParsePow());   // 右结合
    return v;
  }
  double ParseUnary() {
    Skip();
    if (Eat(L'-')) return -ParseUnary();
    if (Eat(L'+')) return ParseUnary();
    return ParseAtom();
  }
  double ParseAtom() {
    Skip();
    if (Eat(L'(')) {
      double v = ParseExpr();
      if (!Eat(L')')) ok = false;
      return v;
    }
    size_t st = i;
    while (i < s.size() && (iswdigit(s[i]) || s[i] == L'.')) ++i;
    if (st == i) { ok = false; return 0; }
    return _wtof(s.substr(st, i - st).c_str());
  }
};

// v 模式符号分类：下标 0..7 对应 v1..v8
const wchar_t* const kVCat[8][10] = {
    {L"。", L"，", L"、", L"；", L"：", L"？", L"！", L"…", L"——", L"·"},
    {L"《", L"》", L"（", L"）", L"【", L"】", L"“", L"”", L"‘", L"’"},
    {L"～", L"—", L"–", L"‰", L"℃", L"°", L"±", L"×", L"÷", L"§"},
    {L"→", L"←", L"↑", L"↓", L"↔", L"⇒", L"⇔", L"★", L"☆", L"♥"},
    {L"♡", L"√", L"∞", L"≈", L"≠", L"≤", L"≥", L"∫", L"∑", L"π"},
    {L"Ω", L"¶", L"©", L"®", L"™", L"¥", L"€", L"£", L"¢", L"¤"},
    {L"①", L"②", L"③", L"④", L"⑤", L"⑥", L"⑦", L"⑧", L"⑨", L"⑩"},
    {L"Ⅰ", L"Ⅱ", L"Ⅲ", L"Ⅳ", L"Ⅴ", L"Ⅵ", L"Ⅶ", L"Ⅷ", L"Ⅸ", L"Ⅹ"},
};
}  // namespace

void Engine::Build(NysrfResp* out) {
  // ---- u 模式（拆字）：u + 部件拼音 ----
  // 例：umumu -> 林/相；uriyue -> 明；unvzi -> 好
  // 只在 raw 以 u 开头且后面还有字母时尝试；查不到就继续走正常拼音。
  if (raw.size() >= 3 && (raw[0] == L'u' || raw[0] == L'U')) {
    std::wstring key = raw.substr(1);
    for (auto& c : key) if (c >= L'A' && c <= L'Z') c = (wchar_t)(c + 32);
    // 把连续字母串切成音节：整串先试，再按前缀贪心试
    auto it = sh->chaizi.find(key);
    if (it == sh->chaizi.end()) {
      // 也允许用空格分隔（u mu mu）
      std::wstring spaced;
      for (size_t i = 0; i < key.size(); ++i) {
        if (i) spaced += L' ';
        spaced += key[i];
      }
      it = sh->chaizi.find(spaced);
    }
    if (it != sh->chaizi.end() && !it->second.empty()) {
      all.clear();
      all.reserve(it->second.size());
      for (const auto& w : it->second) {
        Cand c;
        c.text = w;
        auto oit = w.empty() ? sh->chaiziOwn.end() : sh->chaiziOwn.find(w[0]);
        if (oit != sh->chaiziOwn.end() && oit->second.size() > 1) c.comment = oit->second;
        all.push_back(std::move(c));
      }
      out->composing = 1;
      out->english = 0;
      out->commit[0] = 0;
      {
        auto cit = sh->chaiziComp.find(key);
        std::wstring disp = L"u ";
        disp += (cit != sh->chaiziComp.end()) ? cit->second : key;
        wcsncpy_s(out->comp, disp.c_str(), _TRUNCATE);
      }
      SlicePage(out);
      return;
    }
  }


  // ---- v 模式 ----
  //   v + 数字        -> 符号分类（v1 标点 / v2 括号 / v3 单位 / v4 箭头 /
  //                             v5 数学 / v6 特殊 / v7 带圈 / v8 罗马）
  //   v + 算式        -> 直接算结果（v 1+2*3 -> 7）
  // 触发条件故意严格：只有 v 后面紧跟数字或算式才算，nv / lv 这类照常走拼音。
  if (raw.size() >= 2 && (raw[0] == L'v' || raw[0] == L'V')) {
    const std::wstring body = raw.substr(1);
    const bool hasOp = body.find_first_of(L"+-*/%^()") != std::wstring::npos;
    const bool allDigit = !body.empty() &&
                          body.find_first_not_of(L"0123456789.") == std::wstring::npos;
    // (a) 纯数字：符号分类
    if (allDigit && body.size() == 1) {
      const int cat = body[0] - L'0';
      if (cat >= 1 && cat <= 8) {
        all.clear();
        for (int k = 0; k < 10; ++k) all.push_back({kVCat[cat - 1][k], L""});
        out->composing = 1;
        out->english = 0;
        out->commit[0] = 0;
        swprintf_s(out->comp, L"v%d 符号", cat);
        SlicePage(out);
        return;
      }
    }
    // (b) 算式：求值
    if (hasOp || (allDigit && body.size() > 1)) {
      VCalc c(body);
      const double v = c.ParseExpr();
      c.Skip();
      if (c.ok && c.i >= body.size()) {
        const std::wstring r = FormatNum(v);
        if (!r.empty()) {
          all.clear();
          all.push_back({r, L""});
          wchar_t full[64];
          swprintf_s(full, L"%s=%s", body.c_str(), r.c_str());
          all.push_back({full, L""});
          out->composing = 1;
          out->english = 0;
          out->commit[0] = 0;
          wcsncpy_s(out->comp, (L"v " + body).c_str(), _TRUNCATE);
          SlicePage(out);
          return;
        }
      }
    }
  }

  const bool sp = (sh && sh->shuangpin && !raw.empty());
  std::wstring saved;
  if (sp) {
    saved = raw;
    const std::wstring full = ExpandShuangpin(saved);

    if (!full.empty()) raw = full;
  }
  BuildImpl(out);
  if (sp) raw = saved;   // 还原成用户实际敲的双拼串
}

void Engine::BuildImpl(NysrfResp* out) {
  if (english) { // 英文模式走另一条路
    BuildEnglish(out);
    return;
  }
  DWORD s0 = 0;
  size_t dc = 0;
  std::wstring disp = GroupDisplay(&dc);
  wcsncpy_s(out->comp, disp.c_str(), _TRUNCATE);
  // 高亮"光标所在的那个音节段"（搜狗行为：←/→ 移光标，高亮跟着走）
  if (dc > disp.size()) dc = disp.size();
  size_t q1 = (dc == 0) ? std::wstring::npos : disp.find_last_of(L'\'', dc - 1);
  out->selStart = (q1 == std::wstring::npos) ? 0 : (DWORD)(q1 + 1);
  size_t q2 = disp.find(L'\'', dc);
  out->selEnd = (q2 == std::wstring::npos) ? (DWORD)disp.size() : (DWORD)q2;
  if (out->selEnd <= out->selStart) out->selEnd = (DWORD)disp.size(); // 兜底：整串
  out->composing = TRUE;

  cur.clear();
  if (!sh || !sh->dict.Loaded()) {
    all.clear();
    cur.clear();
  SlicePage(out);
    return;
  }

  std::vector<uint16_t> seq;
  std::string tail;
  Segment(raw, seq, tail);
  // 【记录当前音节 key】Learn / WordScore 用它按「词+拼音」查 boostSyl。
  // 放在 Segment 之后 —— 这里才是 seq 真正算出来的地方。
  // 【简拼也要有 key】用户反馈：aqy 下选了很多次「爱奇艺」，它还是停在第 2 页。
  // 原因是 aqy 是简拼（seq 为空或只剩 a），m_curSylKey 为空 -> Learn 不记录 ->
  // 学习完全没生效。这里补上：seq 为空时用 "JP:<原始输入>" 作为学习键，
  // 这样简拼下的选择也能按「同一串首字母」被记住。
  if (sh) {
    if (seq.empty()) {
      std::wstring low;
      for (wchar_t c : raw)
        if (c != L'\'') low += (c >= L'A' && c <= L'Z') ? (wchar_t)(c + 32) : c;
      sh->m_curSylKey = low.empty() ? std::wstring() : (L"JP:" + low);
    } else {
      std::wstring k;
      for (size_t i = 0; i < seq.size(); ++i) {
        if (i) k += L',';
        k += std::to_wstring((unsigned)seq[i]);
      }
      // 有残尾（简拼混全拼，如 aqy 的 qy）时也带上原始输入，避免不同简拼串互相污染
      if (!tail.empty()) {
        std::wstring low;
        for (wchar_t c : raw)
          if (c != L'\'') low += (c >= L'A' && c <= L'Z') ? (wchar_t)(c + 32) : c;
        k += L"|" + low;
      }
      sh->m_curSylKey = k;
    }
  }
  m_joinText.clear(); // 这一轮组合里"拼出来的新词"（供 Learn 判断是否要学）
  m_joinSeq.clear();
  exactHit = false;
  // 0) 智能整句：对整条音节序列做 DP，选分词路径总分最高的组合（长句排最前）
  std::wstring sentence;
  if (seq.size() >= 2) sentence = BuildSentence(seq);

  auto effFreq = [&](uint32_t idx) {
    const DictWord& w = sh->dict.Word(idx);
    // 【关键】boost 是按**简体**存的（Learn() 里存 ToSimp(word)），而词库里可能是繁体
    // （「看着」在 luna_pinyin 里是「看著」）。这里必须同样转简体再查，否则永远查不到，
    // 自学习就等于没生效 —— 实测：kz 里选过"看着"后排序完全不动，就是因为这个。
    auto it = sh->boost.find(sh->dict.SimpText(idx));
    uint32_t boost = it == sh->boost.end() ? 0 : it->second * 10000;
    // 生僻词惩罚：取各字最小语料频次
    uint32_t score = w.minCharFreq;
    if (score == 0 && !w.text.empty() && w.simp.empty()) {
      score = (uint32_t)-1;
      for (wchar_t c : w.text) {
        auto cf = sh->charFreqCh.find(c);
        uint32_t v = cf == sh->charFreqCh.end() ? 0 : cf->second;
        if (v < score) score = v;
      }
    }
    // 【尺度必须统一】charFreq 是"字级计数"（量级百万），w.freq 是"词级计数"（量级千）——
    // 直接相加等于**只有字频在起作用**，词频完全被淹没。这正是 bj 里"北京"输给"本家"的
    // 原因（"京"不如"本/家"常见），跟词频数据好坏无关。用对数把字频压回同量级。
    // 早期"国 字频为 0 -> gj 里 国家 被 公家 挤掉"已由上面"繁体字频补记到简体"修好，
    // 所以这里不再需要重惩罚，只要让生僻词自然沉底即可。
    score = (uint32_t)(log(1.0 + (double)score) * 12.0);
    return w.freq + boost + score;
  };
  // 用户使用次数（0 = 没用过）。同样必须按简体查 —— 见 effFreq 里的说明。
  auto userCount = [&](uint32_t idx) -> uint32_t {
    auto it = sh->boost.find(sh->dict.SimpText(idx));
    return it == sh->boost.end() ? 0 : it->second;
  };
  // 最近一次使用的序号（0 = 没用过）
  auto userRecency = [&](uint32_t idx) -> uint32_t {
    auto it = sh->lastUse.find(ToSimp(sh->dict.Word(idx).text));
    return it == sh->lastUse.end() ? 0 : it->second;
  };
  // 排序：**用过的词整层排在最前**，层内按使用次数从多到少；次数相同则**最近用过的在前**；
  // 都没用过（或都一样）时按基础分。
  //
  // 为什么必须分层：原来是单一分数 词频 + 次数×10000 + 字频 —— 用一次只加 10000，
  // 压不过基础分更高的词。实测：kz 里"看着"排第 3，选中用掉一次后只升到第 2
  // （"卡住"基础分更高仍居首）。用户要的是"用过的词排到第一个，依次类推"，
  // 也就是**用户习惯优先于语料统计**——这是所有输入法自学习的通行做法。
  auto betterCand = [&](uint32_t a, uint32_t b) {
    const uint32_t ua = userCount(a), ub = userCount(b);
    if (ua != ub) return ua > ub;
    const uint32_t ra = userRecency(a), rb = userRecency(b);
    if (ra != rb) return ra > rb;
    // 词长优先：**短词在前、长词往后**（用户要求）。放在用户习惯之后，不影响自学习。
    // 主流输入法也是这个次序 —— 想打两个字却先蹦出一个七字短语很烦人；顺带修好了
    // "十个"被"十个指头咬着都痛"顶到第二页的问题。
    // 注：整句候选不走这个排序（它在前面按"智能整句排最前"直接插到队首）。
    const size_t la = sh->dict.Word(a).text.size(), lb = sh->dict.Word(b).text.size();
    if (la != lb) return la < lb;
    // 单字母输入（简拼退化成"首字母"）按**字频**排：词频最高的单字是「六」这种，
    // 但用户输 l 期望的是「了/来/里」。只对单字母生效，不影响正常多字母输入。
    if (raw.size() == 1) {
      auto charFreqOf = [&](uint32_t idx) -> uint64_t {
        const std::wstring& t = sh->dict.Word(idx).text;
        uint64_t s = 0;
        for (wchar_t c : t) {
          auto cf = sh->charFreqCh.find(c);
          if (cf != sh->charFreqCh.end()) s += (uint64_t)cf->second;
        }
        return s;
      };
      const uint64_t fa = charFreqOf(a), fb = charFreqOf(b);
      if (fa != fb) return fa > fb;
    }
    return effFreq(a) > effFreq(b);
  };
  auto pushSorted = [&](std::vector<uint32_t>& v) {
    std::sort(v.begin(), v.end(), betterCand);
  };

  // 主路径有没有"常用多字词"命中：决定混合简拼结果插最前还是垫底。
  // 只认常用多字词：nengbneng 的单字"能"不该把"能不能"挤掉；tamenshi 那种
  // 生僻多字完全匹配（他们生）也不该算数 —— 与下方 haveUsable 同一口径。
  bool exactMulti = false;
  // 残尾补全出来的词（nih -> tailFirst 你好/你还…）：它们是“精确补全”，
  // tierOf 里要和完整匹配的多字词同层，不能被当成模糊词/非精确词沉底。
  std::vector<std::wstring> tailExact;
  // 1) 完全匹配
  if (!seq.empty()) {
    // 末音节只打了一半时（zhongg / beij），能配上它的词才是用户想要的，
    // 所以要排在单字完全匹配**前面** —— 否则会被几百个同音单字挤出 90 个名额。
    std::vector<Cand> tailFirst;
    if (!tail.empty()) {
      std::vector<uint32_t> v2;
      sh->dict.QueryPartial(seq, tail, 200, v2);
      pushSorted(v2);
      // 【首字一致性】单音节残尾（nih -> ni + h）时，前一个音节是有歧义的（你/拟/泥…）。
      // 搜狗 nih 第1页是 你好/你还/你和/你会…，几乎全是「你」开头 —— 因为 ni 段最高频
      // 单字是「你」。把 QueryPartial 结果中以该单字开头的词稳定提前，其余保持词频顺序。
      // zhongg 同样会把「中国/中共/中古…」的中字词排到忠告/终归之前。
      if (seq.size() <= 1) {
        std::vector<uint32_t> vtop;
        sh->dict.QueryExact(seq, vtop);
        pushSorted(vtop);
        if (!vtop.empty()) {
          const std::wstring& tt = sh->dict.Word(vtop.front()).text;
          if (!tt.empty()) {
            const wchar_t topChar = tt[0];
            std::stable_partition(v2.begin(), v2.end(), [&](uint32_t idx) {
              const std::wstring& t = sh->dict.Word(idx).text;
              return !t.empty() && t[0] == topChar;
            });
          }
        }
      }
      for (uint32_t idx : v2) {
        if (tailFirst.size() >= (size_t)kMaxAll) break;
        const DictWord& w = sh->dict.Word(idx);
        std::wstring rest;
        for (size_t k = seq.size(); k < w.syls.size(); ++k) {
          if (!rest.empty()) rest += L"'";
          rest += sh->dict.SyllableText(w.syls[k]);
        }
        tailFirst.push_back({w.text, rest});
        tailExact.push_back(ToSimp(w.text));
      }
    }
    if (!tailFirst.empty()) exactMulti = true; // 残尾能接出词（zhongg->中国）= 强多字信号

    std::vector<uint32_t> v;
    sh->dict.QueryExact(seq, v);
    pushSorted(v);
    if (!v.empty()) exactHit = true; // 任意完全匹配（含单字）：完整切分就信任切分
    for (uint32_t idx : v) {
      const DictWord& w = sh->dict.Word(idx);
      if (w.syls.size() >= 2 && IsCommonText(ToSimp(w.text))) { exactMulti = true; break; }
    }
    for (uint32_t idx : v) {
      // 跳过词库里挂错读音的单字：dict.bin 是 luna_pinyin 繁体源，碎 被挂到 cui、
      // 洒 被挂到 cui/xian、衰 被挂到 cui。不跳过的话打 cui 首选会出现「碎」。
      const DictWord& ww = sh->dict.Word(idx);
      if (ww.syls.size() == 1 && !ww.text.empty() && !seq.empty()) {
        auto bit = sh->badPinyin.find(ww.text[0]);
        if (bit != sh->badPinyin.end()) {
          bool bad = false;
          for (uint16_t b : bit->second) {
            if (b == seq[0]) { bad = true; break; }
          }
          if (bad) continue;
        }
      }
      cur.push_back({ww.text, L""});   // 不再带 <EXACT> 标记（会被当提示显示给用户）
    }

    // 1.5) 智能纠错：切分不完整（有残尾，如 nihhao 的 hhao）或没有命中多字词时，
    // QWERTY 邻键/换位/漏键变体重走查询，结果按词分排序插到最前。
    // 完整切分的单音节输入（neng→能）不触发——否则邻键词（heng 横步）会污染候选。
    if (raw.size() >= 3 && (!tail.empty() || !exactHit)) {
      std::vector<Cand> corr;
      CorrectRaw(corr);
      if (!corr.empty()) {
        // 纠错结果放最前，还是放最后？
        //   切分**不完整**（有残尾，如 nihhao 的 hhao）-> 放最前：这一串本来就切不干净，
        //       必须让"漏掉多余键/相邻键"的解释先露头，否则会被同音单字占满名额。
        //   切分**完整**只是精确查询没命中（如 mihao）-> 放最后：完整切分说明切分本身
        //       可信，此时"模糊音/相邻音"路径给出的意图词更靠谱，别让 QWERTY 邻键撞出的
        //       高频词（mihao -> 日好）抢在最前。实测这两个用例正好一正一反。
        if (!tail.empty()) cur.insert(cur.begin(), corr.begin(), corr.end());
        else cur.insert(cur.end(), corr.begin(), corr.end());
      }
    }

    // 2) 没有"可用"候选时词组拼接。
    // 注意不能只判断 cur.empty()：词典里可能存在生僻的三音节精确匹配（tamenshi 就是），
    // 于是 cur 非空、拼接被跳过，而那条生僻词随后又被生僻字过滤丢掉 —— 最后什么都没有。
    bool haveUsable = false;
    for (auto& c : cur)
      if (IsCommonText(ToSimp(c.text))) { haveUsable = true; break; }
    if (!haveUsable && tailFirst.empty() && seq.size() > 1) { // 纠错有结果时不拼接
      std::wstring j = JoinPhrase(seq);
      if (!j.empty()) {
        m_joinText = j; // 用户采纳它 -> Learn() 会把它记进自动词表
        m_joinSeq = seq;
        cur.push_back({j, L"<JP>"});
      }
    }

    // 拼接和整句抢首选：<JP> 会被末道排序抬到最前。长句里拼接常常比 DP 整句更准
    // （我们一起吃饭吧 vs 我们一七吃饭吧），但 sanhaomiao 的拼接「三好庙」不如整句「三毫秒」。
    // 用同一音节序列上的最长词典覆盖分比较，整句更高就取消拼接的置顶标记。
    if (!sentence.empty() && !m_joinText.empty() && ToSimp(m_joinText) != ToSimp(sentence) &&
        sentence.size() == seq.size() && m_joinText.size() == seq.size()) {
      auto phraseScore = [&](const std::wstring& text) -> std::pair<int, double> {
        const size_t n = seq.size();
        std::vector<int> cover(n + 1, -1);
        std::vector<double> best(n + 1, -1e100);
        cover[0] = 0;
        best[0] = 0;
        for (size_t i = 0; i < n; ++i) {
          if (cover[i] < 0) continue;
          const size_t remain = n - i;
          const size_t maxLen = remain < 6 ? remain : 6;
          for (size_t len = 1; len <= maxLen; ++len) {
            uint32_t freq = 0;
            bool hit = false;
            std::vector<uint16_t> sub(seq.begin() + (ptrdiff_t)i,
                                      seq.begin() + (ptrdiff_t)(i + len));
            std::vector<uint32_t> v;
            sh->dict.QueryExact(sub, v);
            const std::wstring piece = text.substr(i, len);
            for (uint32_t idx : v) {
              if (sh->dict.SimpText(idx) == piece || sh->dict.Word(idx).text == piece) {
                freq = sh->dict.Word(idx).freq;
                hit = true;
                break;
              }
            }
            if (!hit && len == 1) {
              hit = true;
              freq = 1;
            }
            if (!hit) continue;
            const int cov = cover[i] + (len >= 2 ? (int)len : 0);
            const double sc = best[i] + log(1.0 + (double)freq);
            if (cov > cover[i + len] || (cov == cover[i + len] && sc > best[i + len])) {
              cover[i + len] = cov;
              best[i + len] = sc;
            }
          }
        }
        return {cover[n], best[n]};
      };
      const auto ss = phraseScore(sentence), js = phraseScore(m_joinText);
      if (ss > js) {
        for (auto& c : cur) {
          if (c.comment == L"<JP>" && ToSimp(c.text) == ToSimp(m_joinText)) c.comment.clear();
        }
      }
    }

    // 1.6) 整串切干净、但词典没有这么长的精确词时，补较短音节前缀上的词。
    // nizaiganma / sanhaomiao 这类输入，用户仍需要「你在干什么」「三号木杆」。
    // 放在拼接之后：长句仍要靠拼接保住「我们一起吃饭吧」这类首选。
    if (!exactHit && tail.empty() && seq.size() > 2) {
      std::unordered_set<std::wstring> seenPre;
      for (auto& c : cur) seenPre.insert(ToSimp(c.text));
      for (size_t n = seq.size() - 1; n >= 2; --n) {
        std::vector<uint16_t> pre(seq.begin(), seq.begin() + (ptrdiff_t)n);
        std::vector<uint32_t> ve, vp;
        sh->dict.QueryExact(pre, ve);
        sh->dict.QueryPrefix(pre, 20, vp);
        pushSorted(ve);
        pushSorted(vp);
        auto take = [&](uint32_t idx) {
          const std::wstring t = sh->dict.SimpText(idx);
          if (t.size() < 2 || !IsCommonText(t)) return;
          if (!seenPre.insert(t).second) return;
          if (cur.size() >= kMaxAll) return;
          cur.push_back({t, L""});
        };
        for (uint32_t idx : ve) take(idx);
        for (uint32_t idx : vp) take(idx);
      }
    }

    // 3) 前缀联想（末音节已打全时才做；只打了一半的情况由上面的 tailFirst 覆盖）
    //    长词联想强化：排序加长度加成，3 字以上的词/短语不会被 1-2 字高频词全部挤出视野。
    //    【但要跟输入长度挂钩】用户反馈打 jx（2 个字母）时候选 2/3 是「匠心独运」「今夕是何年」，
    //    而 进行 / 举行 / 机械 这些常用两字词被挤到 4/5/6 —— 因为长词无条件 +400*len。
    //    正确做法：词的音节数不能显著超过已输入的字母数（一个字至少要 2 个字母）。
    if (tail.empty()) {
      std::vector<uint32_t> v3;
      sh->dict.QueryPrefix(seq, 300, v3);
      // 用「已输入的音节数」而不是字母数：双拼下 jx 只有 2 个字母却是 2 个音节，
      // 用 raw.size() 会把所有多字词都判成「输入不够」。
      // 【词长要和输入长度匹配】用户反馈打 jx 时前三名是「匠心独运」「今夕是何年」，
      // 而 进行 / 举行 / 机械 这些常用两字词被挤到后面。
      // 原来只按 +400*len 加分（长词永远占优），完全不看输入够不够。
      // 现在：词的音节数超过已输入音节数就按缺口扣分，长词只在输入确实够长时才加分。
      const int typedSyl = (int)raw.size();   // 全拼≈音节数；双拼也是（jx=2）
      auto lenBias = [&](uint32_t idx) {
        const int len = (int)sh->dict.Word(idx).syls.size();
        const int deficit = len - typedSyl;
        int s2 = (int)WordScore(idx) + 400 * (len - 2);
        if (deficit > 0) s2 -= 2500 * deficit;   // 输入不够长：狠扣
        return s2;
      };
      std::stable_sort(v3.begin(), v3.end(),
                       [&](uint32_t a, uint32_t b) { return lenBias(a) > lenBias(b); });
      for (uint32_t idx : v3) {
        if (cur.size() >= kMaxAll) break;
        const DictWord& w = sh->dict.Word(idx);
        std::wstring rest;
        for (size_t k = seq.size(); k < w.syls.size(); ++k) {
          if (!rest.empty()) rest += L"'";
          rest += sh->dict.SyllableText(w.syls[k]);
        }
        cur.push_back({w.text, rest.empty() ? L"<TAIL>" : rest});
      }
    }

    if (!tailFirst.empty()) { // 末音节联想词排最前
      std::vector<Cand> merged = std::move(tailFirst);
      for (auto& c : cur) merged.push_back(c);
      cur.swap(merged);
    }

    // 4.5) 模糊音：主查询结果不足时，用模糊等价音节序列扩展查询
    //（z↔zh、c↔ch、s↔sh、n↔l、f↔h、l↔r、an↔ang、en↔eng、in↔ing、uan↔uang、ian↔iang）
    if (sh->fuzzy && seq.size() <= 8) {
      std::vector<std::vector<uint16_t>> fseqs;
      FuzzyVariants(seq, fseqs);
      // B1: 先收集全部模糊命中，按词频降序排（原来按 dict 查询顺序追加，常见词上不来）
      std::vector<uint32_t> fidx;
      for (auto& fs : fseqs) {
        std::vector<uint32_t> vf;
        sh->dict.QueryExact(fs, vf);
        pushSorted(vf);
        for (uint32_t idx : vf) fidx.push_back(idx);
      }
      std::stable_sort(fidx.begin(), fidx.end(),
                       [&](uint32_t a, uint32_t b) { return WordScore(a) > WordScore(b); });
      std::vector<Cand> fc;
      for (uint32_t idx : fidx) {
        if (fc.size() >= 12) break;
        const DictWord& w = sh->dict.Word(idx);
        const std::wstring txt = ToSimp(w.text);
        if (!IsCommonText(txt)) continue;
        bool dup = false;   // 主路径已有的词不再重复加
        for (auto& c : cur) {
          if (c.text == txt) {
            dup = true;
            break;
          }
        }
        if (dup) continue;
        fc.push_back({txt, L""});   // 不再带 <FUZZY> 标记（会被当提示显示给用户）
      }
      if (!fc.empty()) {
        // 落位判据（第二版）：直接比词频。
        //   topMain  = 主序列精确命中里词频最高的那个
        //   topFuzzy = 模糊命中里词频最高的那个
        // 只有 topFuzzy 明显高于 topMain 时才前插 —— 这样
        //   lihao(理好 vs 你好) / jingtian(景天 vs 今天) / cuangguo(闯过 vs 中国) 会把正确的词提到前面，
        //   nihao(你好 vs 理好) / zhongguo(中国) 这类正常输入不受影响。
        uint32_t topMain = 0;
        {
          std::vector<uint32_t> vmain;
          sh->dict.QueryExact(seq, vmain);
          if (!vmain.empty()) {
            std::stable_sort(vmain.begin(), vmain.end(),
                             [&](uint32_t a, uint32_t b) { return WordScore(a) > WordScore(b); });
            topMain = WordScore(vmain.front());
          }
        }
        // 只在「模糊首选是多字词」且词频明显更高时才前插 ——
        // 单字（传/穿/船）词频极高，前插会把 118 基准打崩（实测掉到 116）。
        uint32_t topFuzzy = 0;
        for (uint32_t idx : fidx) {
          if (sh->dict.Word(idx).text.size() >= 2) { topFuzzy = WordScore(idx); break; }
        }
        // B1+：拼接残词检测。
        // 主路径首选若不是词典里的独立词条（只是逐字拼出来的残词，如 lihao 的「理好」），
        // 说明用户很可能错打了声母/韵母（n->l），此时模糊命中的真词（「你好」）应该排前面。
        // 反之 nihao 的「你好」是真词条，保持原排序，不打扰正常输入。
        bool frontInDict = false;
        if (!cur.empty()) {
          const std::wstring ft = ToSimp(cur.front().text);
          std::vector<uint32_t> vm;
          sh->dict.QueryExact(seq, vm);
          for (uint32_t idx : vm) {
            if (ToSimp(sh->dict.Word(idx).text) == ft) {
              frontInDict = true;
              break;
            }
          }
        }
        // 组合判据：
        //  · 主路径首选是词典词条（理好/景天/山海关都是！）-> 沿用原 1.5 倍门槛，
        //    只在词频明显更高时才前插（jingtian->今天、sanghai->上海 靠这条）
        //  · 主路径首选是拼接残词（不是词条）-> 放宽到 >= 即可（这是纯误打的强信号）
        const bool fuzzyWins =
            (topFuzzy > 0) && (frontInDict ? (topFuzzy * 2 >= topMain * 3) : (topFuzzy >= topMain));
        if (fuzzyWins) {
          std::vector<Cand> merged = fc;
          for (auto& c : cur) merged.push_back(c);
          cur.swap(merged);
        } else {
          for (auto& c : fc) cur.push_back(c);
        }
      }
    }
  }

  // 5) 混合简拼联想：先算出来存着，落位（插最前还是垫底）等主路径全部走完再定。
  //    不能再用 cur.empty() 当门：nengbneng 会被 Segment 切成 seq=[neng]、tail="bneng"，
  //    主路径凭单字"能"就把 cur 填满，门永远不开 —— "能不能"谁都给不出来。
  std::vector<Cand> vm;
  MixQuery(raw, vm);

  // 6) 简拼：全字母、无分隔号、且字母没有全部被音节覆盖
  bool allLetters = true;
  for (wchar_t c : raw)
    if (c != L'\'' && !(c >= L'a' && c <= L'z')) { allLetters = false; break; }
  if (allLetters && raw.size() >= 2 && raw.find(L'\'') == std::wstring::npos) {
    // 【只统计真正匹配的音节】原来这里写成 `covered = tail.size()` 再累加音节长度，
    // 等于把「没匹配上的残尾」也算成已覆盖 —— 于是 covered 永远等于 raw.size()，
    // 简拼分支除了 seq 为空的情况（jh/gj/zg）之外**从来不执行**。
    // 用户实测：ah 明明有 31 个首字母 ab 匹配的词（安徽/爱好/爱护/懊悔…），却一个都不出；
    // aqy / aq / anqy 同样失效。去掉 tail.size() 后覆盖率判断才正确。
    size_t covered = 0;
    if (sh->dict.Loaded()) {
      for (uint16_t id : seq) covered += sh->dict.SyllableText(id).size();
    } else {
      covered = raw.size();
    }
    if (seq.empty() || covered != raw.size()) {
      std::string ini;
      for (wchar_t c : raw)
        if (c != L'\'') ini += (char)c;
      std::vector<uint32_t> v;
      sh->dict.QueryJianpin(ini, 100000, v);
      pushSorted(v);
      // 【简拼结果必须插到前面】用户反馈 ah 打不出「安徽/爱好/爱护」。
      // 原因：a 是合法音节，cur 里已经有 90 个 a 的同音字，kMaxAll 直接满了，
      // 简拼结果 append 不进去。而简拼命中是用户的**真实意图**，
      // 所以要插到前面（整句/首选之后），而不是追加到 90 名之外。
      if (!v.empty()) {
        std::vector<Cand> jp;
        jp.reserve(v.size() < 9 ? v.size() : 9);
        for (uint32_t idx : v) {
          if (jp.size() >= 9) break;
          jp.push_back({sh->dict.Word(idx).text, L"<JP>"});   // 内部标记：末道排序据此置顶
        }
        if (!jp.empty()) {
          std::vector<Cand> merged;
          merged.reserve(cur.size() + jp.size());
          // 保留前 1 名（用户真正打的那个音节的最高频字），简拼结果紧随其后
          size_t head = cur.size() ? 1 : 0;
          for (size_t i = 0; i < head && i < cur.size(); ++i) merged.push_back(cur[i]);
          for (auto& c : jp) merged.push_back(c);
          for (size_t i = head; i < cur.size(); ++i) merged.push_back(cur[i]);
          cur.swap(merged);
        }
      }
      // 简拼联想：整串都是缩写（没识别出任何完整音节）时，也给出首字母更短的词。
      // 例 gjd（国家队）-> 也应给出 gj 的"国家"。只在 seq 为空时做，
      // 否则正常全拼输入（zhongguo…）会被塞进一堆无关的简拼词。
      if (seq.empty()) {
        for (int cut = (int)ini.size() - 1; cut >= 2 && cur.size() < (size_t)kMaxAll; --cut) {
          std::vector<uint32_t> vs;
          // maxOut 是**按插入序**截断的，给小了会把高频词漏掉（国家 曾在 200 名之后），
          // 所以这里给足；真正的排序与截断交给下面的 pushSorted 和 kMaxAll。
          sh->dict.QueryJianpin(ini.substr(0, cut), 1000000, vs);
          pushSorted(vs);
          for (uint32_t idx : vs) {
            if (cur.size() >= kMaxAll) break;
            cur.push_back({sh->dict.Word(idx).text, L""});
          }
        }
      }
    }
  }

  // 智能整句排最前（DP 已保证它是最优分词路径；长句时它就是用户想打的）
  // 整句候选插到队首 —— 但**只在没有多字词能完整覆盖输入时**。
  // 否则 wei|shen|me 这类输入会被"拼凑"出来的整句（委身么/为身么）压住真正的词「为什么」。
  // exactMulti 是上面算好的信号："主路径命中了常用多字词"。
  if (!sentence.empty() && seq.size() >= 2 && !exactMulti) {
    // 若队首已经是**常用多字词**（例如 mihao 的「美好」，它来自拼接路径、没有 <EXACT> 标记），
    // 说明主路径其实已经给出了不错的多字答案，此时整句候选（「日好」）不应抢它的位置。
    // 长句输入不受影响：那些输入队首多为单字或非常用词，仍会插入整句。
    // 只在**2 音节输入**（如 mihao）时生效：这类输入本来就该由常用双字词作答，
    // 整句候选（日好）不该抢位。3 音节以上的长句必须保留整句候选，否则长句准确率暴跌
    // （实测放开到所有输入后 92% -> 70%）。
    bool frontIsCommonWord = false;
    if (seq.size() == 2 && !cur.empty()) {
      const std::wstring& ft = cur.front().text;
      if (ft.size() >= 2 && IsCommonText(ToSimp(ft))) frontIsCommonWord = true;
    }
    if (!frontIsCommonWord) cur.insert(cur.begin(), {sentence, L"<SENT>"});
  }

  // 极窄多击容错：仅当原串**末尾两个字符相同**（最后一位是打重的键，如 zhongguoo 的
  // "oo"）时，删除末尾那个字符 → 重新切分命中**多字常用词**，则置顶。条件刻意收窄到
  // 不会误伤：zhongguo(末尾guo不重)、nihaoa(末尾a前是o不重)、zaochen、woshi 都不触发；
  // 删后是单字(haoo→好)也不置顶。general 版(任意位置删除置顶)已证伪，见文档§14.12。
  if (tail.empty() && seq.size() >= 2 && raw.size() >= 4) {
    std::wstring b2;
    for (wchar_t c : raw) if (c != L'\'' && c >= L'a' && c <= L'z') b2 += c;
    if (b2.size() >= 3 && b2[b2.size() - 1] == b2[b2.size() - 2]) {
      std::wstring v = b2.substr(0, b2.size() - 1);
      std::vector<uint16_t> s2;
      std::string t2;
      Segment(v, s2, t2);
      if (t2.empty() && s2.size() >= 2) {
        std::vector<uint32_t> vi;
        sh->dict.QueryExact(s2, vi);
        for (uint32_t idx : vi) {
          const DictWord& w = sh->dict.Word(idx);
          if (w.syls.size() >= 2 && IsCommonText(ToSimp(w.text))) {
            std::wstring t = ToSimp(w.text);
            auto eq = [&](const Cand& c) { return ToSimp(c.text) == t; };
            auto it = std::find_if(cur.begin(), cur.end(), eq);
            if (it == cur.end()) cur.insert(cur.begin(), Cand{t, L""});
            else if (it != cur.begin()) { Cand c = *it; cur.erase(it); cur.insert(cur.begin(), std::move(c)); }
            break;
          }
        }
      }
    }
  }

  // 5.5) 混合简拼结果落位：主路径没有"常用多字词"命中时插最前 —— 带缩写的输入
  //      （zguo / nengbneng），多字展开才是本意，单字同音字和拼接残词都得让路；
  //      已有多字词（zhongg 的 tailFirst 中国）就垫底，别稀释正常候选。
  //      必须放在整句之后：带残尾的输入整句只覆盖 seq 部分（能能），是残词，
  //      不能压在"能不能"前面。
  if (!vm.empty()) {
    // 【混合简拼联想的候选打 <JP2> 标记】用户反馈：aqy 的候选（爱奇艺/安全眼罩/安全员…）
    // 永远停在第 2 页。查下来 aqy 的 seq=[0]（a 是合法音节），所以第 6 步的简拼分支
    // （要求 seq 为空）根本不执行；这些词其实来自这里 —— MixQuery 的混合简拼联想。
    // 它们没标记，末道排序就当普通词排，被 a 的同音单字挤到第 2 页。
    // 打上 <JP2> 后 tierOf 给 50（高于单字的 5-7，低于精确简拼的 99），就能排到前面。
    for (auto& c : vm) {
      if (c.comment.empty()) c.comment = L"<JP2>";
    }
    if (exactMulti) {
      for (auto& c : vm) {
        if (cur.size() >= kMaxAll) break;
        cur.push_back(std::move(c));
      }
    } else {
      cur.insert(cur.begin(), std::make_move_iterator(vm.begin()),
                 std::make_move_iterator(vm.end()));
    }
  }

  // 候选统一转简体（词库与语料都是繁体来源）。必须放在去重之前：
  // "與" 和 "与" 转完都是 "与"，去重后自然合成一条，且保留排名更高的那个。
  if (sh && !sh->t2s.empty())
    for (auto& c : cur) c.text = ToSimp(c.text);

  // 滤掉生僻字候选（㮶㔹 / ㄕㄚ 那种），否则它们会占着候选位。
  // 注意：整句候选也会过这道滤网——句中全是生僻字时整句会被滤掉（可接受）。
  {
    std::vector<Cand> keep;
    keep.reserve(cur.size());
    for (auto& c : cur)
      if (IsCommonText(c.text)) keep.push_back(c);
    cur.swap(keep);
  }

  // 符号类候选（①② Ⅰ → ★ ♥ ￥ $ 等非汉字）排到汉字之后，并给**第一页末尾留 2 个位置**。
  // 用户反馈：打 my / meiyuan 时候选第一位是 "$"，空格一按就把符号打出去了；
  // 但纯"符号全部靠后"又会让 my / jiantou 这类汉字词正好占满 9 个时把符号挤到第 2 页。
  // 所以按「前 7 个汉字词 → 2 个符号 → 其余汉字词 → 其余符号」重排（组内保持原顺序，
  // 即词频/使用次数决定的相对次序不变），效果就是符号固定落在第一页最后几个。
  {
    std::vector<Cand> words, syms;
    words.reserve(cur.size());
    syms.reserve(cur.size() / 4 + 4);
    for (auto& c : cur) {
      bool hasCJK = false;
      for (wchar_t ch : c.text)
        if (ch >= 0x4E00 && ch <= 0x9FFF) { hasCJK = true; break; }
      (hasCJK ? words : syms).push_back(c);
    }
    // 第一页 9 个：汉字词在前、末 2 个留给符号。
    // 取 8 而不是 7，是因为合并前/后还可能有候选被插到最前（整句、首选等），
    // 实测会顶掉一位；给 8 才能让符号正好落在 8、9 两位。
    const size_t kHeadWords = 8;
    std::vector<Cand> merged;
    merged.reserve(cur.size());
    size_t wi = 0, si = 0;
    for (; wi < words.size() && wi < kHeadWords; ++wi) merged.push_back(words[wi]);
    for (; si < syms.size() && si < 2; ++si) merged.push_back(syms[si]);
    for (; wi < words.size(); ++wi) merged.push_back(words[wi]);
    for (; si < syms.size(); ++si) merged.push_back(syms[si]);
    cur.swap(merged);
  }



  // 【候选补齐】用户反馈：打 zhidan 只有 2 页 18 个，而单独打 zhi 有 10 页 90 个。
  // 这里在收尾前把「每个音节的同音单字」补齐（最多到 kMaxAll），翻页才有内容。
  //
  // 【插入位置很关键】先 append 到 cur 末尾，实测第 4 位起仍是生僻字（栉/熾/鴙/觜），
  // 常用字（之/只/制/知）被排到了第 2 页。原因是末尾那段排序受其它步骤影响，不可靠。
  // 改成：补齐的单字按 WordScore 降序排好后，**插到前 3 名之后**（第 4 位起），
  // 这样常用同音字一定出现在第一页。
  if (cur.size() < kMaxAll && !seq.empty() && sh && sh->dict.Loaded()) {
    std::vector<Cand> padded;
    for (uint16_t sid : seq) {
      if (cur.size() + padded.size() >= kMaxAll) break;
      std::vector<uint32_t> v1;
      sh->dict.QueryExact(std::vector<uint16_t>{sid}, v1);
      std::stable_sort(v1.begin(), v1.end(), [&](uint32_t a, uint32_t b) {
        return WordScore(a) > WordScore(b);
      });
      for (uint32_t idx : v1) {
        if (cur.size() + padded.size() >= kMaxAll) break;
        const DictWord& pw = sh->dict.Word(idx);
        if (pw.syls.size() != 1) continue;          // 只要单字
        // 【只对汉字做字频过滤】用户反馈 yi 下看不到 ① —— 因为 ① 这类符号/数字
        // 不在 charfreq.txt 里，字频被当成 0，于是被当「生僻字」过滤掉了。
        // 符号/数字/全角字符一律放行，只对 CJK 汉字做常用度筛选。
        if (pw.text.size() == 1) {
          const wchar_t c0 = pw.text[0];
          const bool isCJK = (c0 >= 0x4E00 && c0 <= 0x9FFF);
          if (isCJK) {
            auto cf = sh->charFreq.find(pw.text);
            const uint32_t f = (cf == sh->charFreq.end()) ? 0 : cf->second;
            if (f < 2000) continue;   // 与末道排序的 common 阈值保持一致
          }
        }
        bool dup = false;
        for (auto& c : cur)
          if (c.text == pw.text) { dup = true; break; }
        for (auto& c : padded)
          if (c.text == pw.text) { dup = true; break; }
        if (dup) continue;
        padded.push_back({pw.text, L""});
      }
    }
    if (!padded.empty()) {
      const size_t pos = cur.size() > 3 ? 3 : cur.size();
      cur.insert(cur.begin() + pos, padded.begin(), padded.end());
    }
  }

  // 【尾部排序】用户反馈：zhidan 的第 4 位起是 栉/熾/鴙/徵/觯/彘 这类生僻字，
  // 而这些来自更早的「组合拼接」路径，不是补齐补进来的。
  // 处理：**保留前 3 名不动**（那是有意义的词/首选），其余按综合分从高到低重排，
  // 让 知/指/制/纸 这类常用同音字排在前面。
  if (cur.size() > 3) {
    std::stable_sort(cur.begin() + 3, cur.end(), [&](const Cand& a, const Cand& b) {
      // Cand 里没有 idx，用文本反查一次分值；查不到按 0 处理（排最后）
      auto scoreOf = [&](const std::wstring& t) -> uint32_t {
        std::vector<uint32_t> vv;
        std::vector<uint16_t> tmp;
        // 直接用整词文本查一次太贵；这里用 dict 的 exact 查询按音节反查不现实。
        // 退而求其次：用 charFreq 里单字的频次做近似（单字候选占绝大多数）。
        if (t.size() == 1) {
          auto cf = sh->charFreq.find(t);
          return cf == sh->charFreq.end() ? 0 : cf->second;
        }
        return 0xFFFFFFFF;   // 多字词（整句/词组）保持在前
      };
      return scoreOf(a.text) > scoreOf(b.text);
    });
  }

  // 去重后收进 all（不再只留 9 个，翻页靠它），再由 SlicePage 切出当前页
  //
  // 【符号保留名额】用户要求：符号放最后几页的固定位置。
  // 但符号（①/②/Ⅰ/℃…）在 cur 里往往排在很后面，直接截断到 kMaxAll(90)
  // 会被汉字挤光 —— 实测 yi 的 ① 就是这样消失的（san 的 ③ 因为同音字少才活下来）。
  // 所以：先按原顺序收集汉字候选到上限，同时**额外保留**最多 kSymSlots 个符号候选，
  // 两者合并后再做后续排序 / 挪位。
  constexpr size_t kSymSlots = 8;
  std::vector<Cand> uniq;
  std::vector<Cand> symKeep;
  for (auto& c : cur) {
    bool hasCJK = false;
    for (wchar_t ch : c.text)
      if (ch >= 0x4E00 && ch <= 0x9FFF) { hasCJK = true; break; }
    if (!hasCJK) {
      if (symKeep.size() >= kSymSlots) continue;   // 符号槽满了就不再收
      bool dup = false;
      for (auto& u : symKeep)
        if (u.text == c.text) { dup = true; break; }
      if (!dup) symKeep.push_back(c);
      continue;
    }
    bool dup = false;
    for (auto& u : uniq)
      if (u.text == c.text) { dup = true; break; }
    if (!dup) uniq.push_back(c);
    if (uniq.size() >= kMaxAll) break;
  }
  if (!symKeep.empty()) uniq.insert(uniq.end(), symKeep.begin(), symKeep.end());

  // 【末道排序】参考搜狗的设计，按**输入音节数**分流，并且分三层：
  //   单音节输入（ku）：
  //     1) 常用单字（charFreq >= 5000）：哭/苦/库/枯/酷
  //     2) 词：苦笑/哭声/苦恼
  //     3) 生僻单字（charFreq < 5000）：砛/桔/硞/貹/佶/圉
  //   多音节输入（zhidan）：词优先 -> 常用单字 -> 生僻单字
  //
  // 之前把「所有单字」都排在词前面，结果第 3 页开始是 砛/桔/硞 这些生僻字，
  // 后面才是 苦笑/哭声（用户截图反馈）。分三层就正常了。
  if (uniq.size() > 3 && sh) {
    // 有残尾（nih: seq=[ni], tail="h"）时，QueryPartial 补出的 你好/你还… 是
    // 按“词”命中的；必须按多音节的分层走（词 tier7 > 常用单字 tier5），
    // 否则会被 90 个 ni 的同音单字挤掉（用户截图：nih 与 ni 完全一样）。
    const bool singleSyl = (seq.size() <= 1 && tail.empty());
    // 【精确匹配集合】必须**先算**，因为 tierOf 要用它区分「精确命中的词」和
    // 「模糊音撞上的词」（shifou 的 是否 是精确，时候 是模糊）。
    std::vector<std::wstring> exactSet;
    {
      std::vector<uint32_t> ve;
      sh->dict.QueryExact(seq, ve);
      exactSet.reserve(ve.size());
      for (uint32_t id : ve) exactSet.push_back(ToSimp(sh->dict.Word(id).text));
      // 残尾补全词（nih→你好…）也是精确命中，走多音节“词优先”那层。
      for (const auto& e : tailExact) exactSet.push_back(e);
    }
    auto isExact = [&](const std::wstring& rawText) -> bool {
      const std::wstring t = ToSimp(rawText);
      // 【诊断】HKCU\Software\nysrf\ExactDbg=1 时，把每次 isExact 的结果打到文件
      {
        static int s_dbg = -1;
        if (s_dbg < 0) {
          DWORD v = 0, sz = sizeof(v), ty = 0;
          HKEY k = nullptr;
          s_dbg = 0;
          if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\nysrf", 0, KEY_READ, &k) ==
              ERROR_SUCCESS) {
            if (RegQueryValueExW(k, L"ExactDbg", nullptr, &ty, (LPBYTE)&v, &sz) ==
                ERROR_SUCCESS) s_dbg = (int)v;
            RegCloseKey(k);
          }
        }
        if (s_dbg) {
          bool hit = false;
          for (const auto& e : exactSet) if (e == t) { hit = true; break; }
          FILE* df = _wfopen(L"C:\\ProgramData\\nysrf\\exactdbg.txt", L"ab");
          if (df) {
            std::wstring line = L"isExact(" + t + L")=" + (hit ? L"true" : L"false") +
                                L" exactSet(" + std::to_wstring(exactSet.size()) + L")=";
            for (size_t i = 0; i < exactSet.size() && i < 12; ++i) line += exactSet[i] + L",";
            line += L"\r\n";
            int n = WideCharToMultiByte(CP_UTF8, 0, line.c_str(), -1, nullptr, 0, nullptr, nullptr);
            if (n > 1) {
              std::string u((size_t)(n - 1), 0);
              WideCharToMultiByte(CP_UTF8, 0, line.c_str(), -1, &u[0], n, nullptr, nullptr);
              fwrite(u.data(), 1, u.size(), df);
            }
            fclose(df);
          }
        }
      }
      for (const auto& e : exactSet)
        if (e == t) return true;
      return false;
    };
    auto tierOf = [&](const Cand& c) -> int {
      // 简拼候选（内部标记 <JP>）一律置顶 —— 搜狗打 ah 时也是直接给安徽/爱好/爱护。
      if (c.comment == L"<JP>") return 99;
      if (c.comment == L"<JP2>") return 50;   // 混合简拼联想（aqy -> 爱奇艺/安全员）
      const bool isWord = (c.text.size() >= 2);
      uint32_t cf = 0;
      if (!isWord) {
        auto it = sh->charFreq.find(c.text);
        if (it != sh->charFreq.end()) cf = it->second;
      }
      const bool common = (!isWord && cf >= 2000);
      // 【单字也要区分精确 / 模糊】用户反馈：打 zhao 时第 3 位出现了「早」、
      // 第 5 位「造」—— 它们的拼音是 zao（不是 zhao），是靠模糊音 z<->zh 进来的。
      // 搜狗打 zhao 只出 zhāo 的字。这里把精确命中的单字单独抬一层，
      // 模糊音命中的单字一律排到它们后面（仍然可以翻到，但不会抢占前排）。
      // 【非汉字候选（符号/数字/①②/罗马数字等）单独一层】
      // 用户反馈：打 yi 看不到 ①。原因是 ① 被 isExact 判成「非精确」落到 tier 1，
      // 而 tier 1 全部排在 kMaxAll(90) 名额之外，于是被彻底挤出候选。
      // 这些符号来自 extra.txt，是用户明确要的功能，给它们一个固定层：
      // 排在精确汉字之后、模糊命中之前，保证能进候选列表。
      const bool cjkText = !c.text.empty() && c.text[0] >= 0x4E00 && c.text[0] <= 0x9FFF;
      if (!cjkText) return 3;      // 符号层（单字/多字都适用）
      const bool exactChar = isExact(c.text);
      if (singleSyl) {
        // 精确常用单字(5) > 精确词(4) > 符号(3) > 精确生僻单字(2) > 模糊命中(1)
        if (!exactChar) return 1;
        if (common) return 5;
        if (isWord) return 4;
        return 2;
      }
      // 多音节：精确词(7) > 模糊词(6) > 精确常用单字(5) > 符号(4) > 精确生僻(3) > 模糊(1)
      if (isWord) return isExact(c.text) ? 7 : 6;
      if (common) return exactChar ? 5 : 1;
      return exactChar ? 3 : 1;
    };
    // 【排序必须尊重用户学习】用户反馈：选了很多次「的」，de 的首选还是「地」。
    // 原因是这里只按 charFreq 排，把 boost（用户选择次数）完全忽略了。
    // 现在把 boost 乘成高位优先级：只要用户选过（boost > 0）就排在同层最前，
    // boost 相同时再按 charFreq。
    // 【boost 只对精确匹配生效】用户反馈 shifou 首选是「时候」而不是「是否」。
    // 时候 的拼音是 shi hou，只能靠**模糊音**（ou<->hou）匹配 shi fou，
    // 但它的学习次数（userdict 里 时候=6 > 是否=1）仍然被算进了排序，
    // 于是模糊匹配的「时候」压过了精确匹配的「是否」。
    // 正确做法：只有该词的音节序列与用户实际输入**完全一致**时才认 boost。
    auto boostOf = [&](const Cand& c) -> uint32_t {
      if (!isExact(c.text)) return 0;          // 模糊命中不给学习权重
      auto it = sh->boost.find(ToSimp(c.text));
      return (it == sh->boost.end()) ? 0 : it->second;
    };
    auto cfOf = [&](const Cand& c) -> uint32_t {
      if (c.text.size() >= 2) return 0;
      auto it = sh->charFreq.find(c.text);
      uint32_t v = (it != sh->charFreq.end()) ? it->second : 0;
      // 【多音字按读音常用度降权】charFreq 是按字统计的，一个多音字的整字字频
      // 会被算到它每一个读音上。典型：见 的字频几乎全来自 jiàn，却让 xian 下的
      // 「见」压过「先」；混 的字频几乎全来自 hùn，却让 gun 下的「混」压过「滚」。
      // readingrank.txt 给出「这个读音在该字里排第几」（0 = 最常用），
      // 这里按排名衰减：第 1 读音 100%、第 2 读音 35%、第 3 读音 15%、更后 8%。
      // 这样常用的自然排前面，而罕见读音**仍然能翻到**（不像黑名单那样直接消失）。
      if (!singleSyl || seq.size() != 1 || !sh->dict.Loaded()) return v;
      const std::wstring key = c.text + L"@" + sh->dict.SyllableText(seq[0]);
      auto rk = sh->readingRank.find(key);
      if (rk != sh->readingRank.end() && rk->second > 0) {
        static const uint32_t kPct[] = {100, 12, 6, 3};   // 非首读音压得更低：长 的字频极高，35% 仍能压过 张
        const uint32_t pct = (rk->second < 4) ? kPct[rk->second] : 8;
        v = (uint32_t)(((uint64_t)v * pct) / 100);
      }
      return v;
    };
    // 【撤销：不做任何首位提升】试过「把第一个精确匹配提到 index 0」，
    // 结果基准从 117/118 崩到 43/118 —— 因为第一个精确匹配是 hash 顺序里
    // 随便撞到的词，不是最合适的那个。前 3 名交给原路径（整句 DP / 词库精确命中）
    // 决定，这里一律不碰。
    // 【最小修正：只把「模糊词占了精确词的位置」这种情况换回来】
    // 试过从头整体排序：shifou 修好了，但 zhidan 的「子弹」被「志丹/纸弹」挤掉、
    // cui 的「碎」又冒出来（黑名单只在精确查询路径生效）。整体排序副作用太大。
    // 现在只做一件事：如果第 1 名是「模糊命中的词」(tier 3)，
    // 而列表里存在「精确命中的词」(tier 4)，就把第一个 tier4 换到第 1 名。
    // 其它情况一律不动，zhidan/cui/nihao 等保持原样。
    // 【黑名单兜底】badpinyin.txt 里的「字+音节」组合在精确查询路径已被跳过，
    // 但模糊音路径还会把它们塞进来（用户实测 cui 又出现「碎」）。
    // 这里是所有路径的汇合点，统一再剔除一次。
    if (sh && !seq.empty()) {
      std::vector<Cand> keep;
      keep.reserve(uniq.size());
      for (const auto& c : uniq) {
        bool bad = false;
        if (c.text.size() == 1) {
          auto bit = sh->badPinyin.find(c.text[0]);
          if (bit != sh->badPinyin.end()) {
            for (uint16_t b : bit->second)
              if (b == seq[0]) { bad = true; break; }
          }
        }
        if (!bad) keep.push_back(c);
      }
      if (keep.size() != uniq.size()) uniq.swap(keep);
    }

    // 【交换已撤销】实测 tierOf 对「志丹」这类词判成 3（isExact 没命中），
    // 于是把「子弹」从第 1 名换走，zhidan 首选变成「志丹」——得不偿失。
    // shifou 的「是否」问题改用数据侧解决（提高是否词频 / 用户多选几次）。
    // 【性能：预计算 tier / boost / charFreq，绝不放进比较函数】
    // 之前把 isExact（遍历 exactSet，最多 369 项）塞进 tierOf，而 tierOf 在
    // stable_sort 的比较函数里调用 —— 复杂度 O(n log n × 369)。
    // 实测引擎单键响应 100-160ms，导致：① 宿主卡顿 ② 超过 DLL 的 120ms 等待被丢弃
    // ③ 候选窗根本不出现。现在一次性算好三个数组，比较函数只读数组，O(n log n)。
    // 【多音节也从头排】用户指出：zhidan 的首选是「子弹」，但子弹是 zi dan，
    // 不是 zhi dan —— 它靠模糊音 zi<->zhi 混进来的，抢占精确词「志丹/纸弹」的位置。
    // 之前保留前 3 名不动是为了让整句 DP 的结果留在首位，但那也让模糊词躲过排序。
    // 现在一律从头按 tier 排（tier 相同按 boost、charFreq），精确词自然在前。
    const size_t from = 0;
    if (uniq.size() > from) {
      std::vector<int> tiers(uniq.size());
      std::vector<uint32_t> boosts(uniq.size()), cfs(uniq.size());
      for (size_t i = 0; i < uniq.size(); ++i) {
        tiers[i] = tierOf(uniq[i]);
        boosts[i] = boostOf(uniq[i]);
        cfs[i] = cfOf(uniq[i]);
      }
      std::vector<size_t> idx(uniq.size() - from);
      for (size_t i = 0; i < idx.size(); ++i) idx[i] = from + i;
      std::stable_sort(idx.begin(), idx.end(), [&](size_t x, size_t y) {
        if (tiers[x] != tiers[y]) return tiers[x] > tiers[y];
        // 【字频为主、学习为辅】用户反馈：zhao 首选是「着」，因为 userdict 里
        // 着(zhao) 被误选过 1 次，而旧逻辑里 boost 的优先级高于字频 ——
        // 选 1 次就压过了 12 倍的字频差（着 36 万 vs 找 42 万？不对，
        // 是 着 36 万 vs 找 3.5 万，现在已经修正为 找 42 万）。
        // 现在改成：每次选择只加 5% 权重，要连选 20 次才能翻倍。
        // 这样「偶尔误选一次」不会盖掉常用度，但「长期偏好」仍然有效。
        const double sx = (double)cfs[x] * (1.0 + 0.05 * (double)boosts[x]);
        const double sy = (double)cfs[y] * (1.0 + 0.05 * (double)boosts[y]);
        if (sx != sy) return sx > sy;
        return boosts[x] > boosts[y];
      });
      std::vector<Cand> reordered;
      reordered.reserve(uniq.size());
      for (size_t i = 0; i < from; ++i) reordered.push_back(uniq[i]);
      for (size_t i : idx) reordered.push_back(uniq[i]);
      uniq.swap(reordered);
    }
  }

  // 【符号统一挪到候选末尾】用户要求：符号放在**最后一页的最后几个固定位置**。
  // 做法：把非汉字候选（①、②、Ⅰ、℃、→、×… 全部保留原相对顺序）从 uniq 里
  // 挑出来追加到末尾 —— 它们自然落在最后一页。
  // 注意：不能删掉它们（用户要这个功能），只是换位置。
  {
    std::vector<Cand> words, syms;
    words.reserve(uniq.size());
    syms.reserve(uniq.size() / 4 + 4);
    for (auto& c : uniq) {
      bool hasCJK = false;
      for (wchar_t ch : c.text)
        if (ch >= 0x4E00 && ch <= 0x9FFF) { hasCJK = true; break; }
      (hasCJK ? words : syms).push_back(c);
    }
    if (!syms.empty()) {
      words.insert(words.end(), syms.begin(), syms.end());
      uniq.swap(words);
    }
  }

  all = std::move(uniq);

  AppendDynamicCands(seq);

    // 【单字补页】多音节输入且候选不足一页时，用**首音节的单字**按词频补满。
  // 词库里多音节组合常常很少（jie tu 只有 截图/捷兔），不补的话整页只显示 2 个；
  // 主流输入法这时都会拿首音节单字把余下格子填满，手感才一致。
  // 【兜底】整串切不出合法拼音时（例如 "ko"），中文候选为空 —— 候选区会什么都没有。
  // 先做「不完整音节的前缀补全」（搜狗行为：ko -> kong/kou 的单字，按词频混排），
  // 补不到再退英文词 + 原串，保证任何输入都有可预览、可上屏的值。
  if (all.empty() && !raw.empty() && sh) {
    std::string p;
    bool ascii = true;
    for (wchar_t c : raw) {
      if (c == L'\'') continue;
      if (c >= L'a' && c <= L'z')
        p += (char)c;
      else if (c >= L'A' && c <= L'Z')
        p += (char)(c - L'A' + 'a');
      else {
        ascii = false;
        break;
      }
    }
    // 前缀补全：所有「以 p 开头、比 p 长」的合法音节（ko -> kong/kou ...），
    // 各取单字，按词频混排（搜狗输 ko 出 孔/空/口/扣/控/抠/寇 就是这条路）。
    if (ascii && !p.empty() && p.size() <= 8) {
      const std::wstring pw(p.begin(), p.end());
      std::vector<uint32_t> phits;
      const auto& syls = sh->dict.syllables();
      for (size_t sid = 0; sid < syls.size(); ++sid) {
        const std::wstring& syl = syls[sid];
        if (syl.size() > pw.size() && syl.compare(0, pw.size(), pw) == 0) {
          std::vector<uint16_t> one{(uint16_t)sid};
          std::vector<uint32_t> v;
          sh->dict.QueryExact(one, v);
          for (uint32_t idx : v) phits.push_back(idx);
        }
      }
      if (!phits.empty()) {
        // 不完整音节的前缀补全必须按**字频**排（不是词频）：
        // 词库里「六」作为独立词的词频很高，按 WordScore 会排到「了」前面；
        // 但用户输 l 的直觉是常用字优先（了/来/里…），所以这里用 charfreq 主排序。
        auto charRank = [&](uint32_t idx) -> uint64_t {
          const std::wstring t = ToSimp(sh->dict.Word(idx).text);
          uint64_t v = 0;
          for (wchar_t c : t) {
            auto cf = sh->charFreqCh.find(c);
            if (cf != sh->charFreqCh.end()) v += (uint64_t)cf->second;
          }
          return v * 1000 + WordScore(idx);
        };
        std::sort(phits.begin(), phits.end(),
                  [&](uint32_t a, uint32_t b) { return charRank(a) > charRank(b); });
        for (uint32_t idx : phits) {
          if (all.size() >= (size_t)kPageSize - 1) break; // 留一格给原串
          std::wstring t = ToSimp(sh->dict.Word(idx).text);
          if (t.empty() || !IsCommonText(t)) continue;
          bool dup = false;
          for (const Cand& c : all)
            if (c.text == t) { dup = true; break; }
          if (!dup) all.push_back(Cand{t, L""});
        }
      }
    }
    if (all.empty() && ascii && !p.empty() && p.size() <= 24) {
      size_t added = 0;
      for (const auto& kv : sh->enWords) {
        if (kv.first.size() >= p.size() && kv.first.compare(0, p.size(), p) == 0) {
          all.emplace_back(Cand{std::wstring(kv.first.begin(), kv.first.end()), L"英文"});
          if (++added >= 8) break;
        }
      }
    }
    // 词表里已有同名单词时也要移到最前（同 BuildEnglish）
    for (auto it = all.begin(); it != all.end(); ++it)
      if (it->text == raw) { all.erase(it); break; }
    all.insert(all.begin(), Cand{raw, L"原样"});
  }
  if (seq.size() >= 2 && all.size() < (size_t)kPageSize) {
    for (size_t si = 0; si < seq.size() && all.size() < (size_t)kPageSize; ++si) {
      std::vector<uint16_t> one{seq[si]};
      std::vector<uint32_t> v1;
      sh->dict.QueryExact(one, v1);
      std::sort(v1.begin(), v1.end(),
                [&](uint32_t a, uint32_t b) { return WordScore(a) > WordScore(b); });
      for (uint32_t idx : v1) {
        if (all.size() >= (size_t)kPageSize) break;
        const std::wstring t = ToSimp(sh->dict.Word(idx).text);
        if (t.empty() || !IsCommonText(t)) continue;
        bool dup = false;
        for (const Cand& c : all)
          if (c.text == t) {
            dup = true;
            break;
          }
        if (!dup) all.push_back(Cand{t, L""});
      }
    }
  }
  // 【切页前统一去重】各动态候选块都是直接 all.insert(...)，绕过了引擎原有的去重，
  // 于是会与词典候选重复（如 er 的"二/贰"各出现两次）。这里统一按文本去重并保留
  // 先出现的那个 —— 动态候选插在页尾，所以保留下来的是词典里那份。
  {
    std::vector<Cand> uniq;
    uniq.reserve(all.size());
    for (const Cand& c : all) {
      bool dup = false;
      for (const Cand& u : uniq)
        if (u.text == c.text) { dup = true; break; }
      if (!dup) uniq.push_back(c);
    }
    all.swap(uniq);
  }
  // 中文模式下也把"原样输入"作为一个候选：输入不是合法拼音（admin/email 这类）时，
  // 把原串放到第一页末尾，用户可以直接选它上屏，不用切英文模式。
  // 只对"尾巴不是任何合法音节前缀"的串生效 —— zhongg 这种还在打音节的不要塞。
  {
    bool rawLetters = !raw.empty();
    for (wchar_t c : raw)
      if (!((c >= L'a' && c <= L'z') || (c >= L'A' && c <= L'Z'))) {
        rawLetters = false;
        break;
      }
    if (rawLetters && raw.size() >= 2 && !tail.empty()) {
      std::wstring tw(tail.begin(), tail.end());
      bool tailIsPrefix = false;
      for (const auto& syl : sh->dict.syllables()) {
        if (syl.size() >= tw.size() && syl.compare(0, tw.size(), tw) == 0) {
          tailIsPrefix = true;
          break;
        }
      }
      if (!tailIsPrefix) {
        for (auto it = all.begin(); it != all.end(); ++it)
          if (it->text == raw) {
            all.erase(it);
            break;
          }
        // 用户反馈（his 永远在最后）：中文模式非拼音串的英文回退，原样输入也要放第一位，
        // 与 BuildEnglish 的“原样输入一律第一位”保持一致（原来这里特意挪到第一页末尾）。
        all.insert(all.begin(), Cand{raw, L"原样"});
      }
    }
  }
    // 【首音节候选（修正落位）】组合 >= 2 音节时，把**第一个音节的常用单字**放到
  // 「所有多字词之后、其它单字之前」。
  //
  // 2026-12-21 用户反馈：zhidan 前 3 个是词（制单/志丹/纸弹），第 4~9 却是
  // 芷/趾/酯/稚/嗭/砥 这些生僻字，而真正匹配到的多字词（脂蛋白/志丹县/掷弹筒/
  // 子弹/只当/至当/值当/自当/治党…）被挤到第 2 页了。
  // 原因是这个块固定插到 all.begin()+3，而且用"all 里已存在就不补"的去重，
  // 结果补出来的全是前面没有的冷僻字，正好把第 4 位以后的多字词全顶掉了。
  // 现在：① 先收首音节字频最高的常用字（最多 6 个）；② 把 all 中同字旧项删掉；
  //       ③ 找到「第一个单字」的位置（即所有多字词末尾）再插入。
  // 这样多字词永远排在所有单字之前；单字区则以首音节常用字打头。
  if (seq.size() >= 2 && sh && sh->dict.Loaded()) {
    std::vector<uint16_t> firstSeq;
    firstSeq.push_back(seq[0]);
    std::vector<uint32_t> firstIds;
    sh->dict.QueryExact(firstSeq, firstIds);
    auto charRank = [&](uint32_t id) -> uint32_t {
      const std::wstring& t = sh->dict.Word(id).text;
      if (t.size() != 1) return 0;
      auto cf = sh->charFreq.find(t);
      return (cf != sh->charFreq.end()) ? cf->second : 0;
    };
    std::stable_sort(firstIds.begin(), firstIds.end(), [&](uint32_t a2, uint32_t b2) {
      const uint32_t ra = charRank(a2), rb = charRank(b2);
      if (ra != rb) return ra > rb;
      return WordScore(a2) > WordScore(b2);
    });
    std::vector<Cand> extraChars;
    for (uint32_t id : firstIds) {
      const DictWord& w2 = sh->dict.Word(id);
      if (w2.text.size() != 1) continue;          // 只要单字
      const std::wstring t2 = ToTradSh(sh, w2.text);
      const std::wstring s2 = ToSimp(t2);
      bool dup = false;
      for (auto& c : extraChars)
        if (ToSimp(c.text) == s2) { dup = true; break; }
      if (!dup) extraChars.push_back(Cand{t2, L""});
      if (extraChars.size() >= 6) break;
    }
    if (!extraChars.empty()) {
      auto isExtraText = [&](const std::wstring& t) -> bool {
        const std::wstring st = ToSimp(t);
        for (const auto& e : extraChars)
          if (ToSimp(e.text) == st) return true;
        return false;
      };
      // ① 删掉 all 里这些字的旧条目（它们可能分散在单字区各处）
      {
        std::vector<Cand> kept;
        kept.reserve(all.size());
        for (auto& c : all)
          if (!isExtraText(c.text)) kept.push_back(c);
        all.swap(kept);
      }
      // ② 插到所有多字词之后、第一个单字之前
      size_t pos = all.size();
      for (size_t i = 0; i < all.size(); ++i) {
        if (all[i].text.size() == 1) { pos = i; break; }
      }
      all.insert(all.begin() + pos, extraChars.begin(), extraChars.end());
      if (all.size() > (size_t)kMaxAll) all.resize((size_t)kMaxAll);
    }
  }
  // 【异切分候选】主切分保留复合韵母；第二条路径把其中一个复合音节拆开，
  // 合并该路径上的精确词和前缀联想。前 6 个主候选不动。
  if (sh && sh->dict.Loaded() && !seq.empty() && tail.empty()) {
    std::vector<Cand> altWords;
    std::vector<uint16_t> aseq;
    if (SegmentAlt(seq, aseq)) {
      std::vector<uint32_t> av, ap;
      sh->dict.QueryExact(aseq, av);
      sh->dict.QueryPrefix(aseq, 20, ap);
      pushSorted(av);
      pushSorted(ap);
      auto takeAlt = [&](uint32_t idx2) {
        const DictWord& w = sh->dict.Word(idx2);
        if (w.text.empty()) return;
        const std::wstring tw = ToSimp(w.text);
        if (!IsCommonText(tw)) return;
        bool dup = false;
        for (auto& c : all)
          if (ToSimp(c.text) == tw) { dup = true; break; }
        for (auto& c : altWords)
          if (ToSimp(c.text) == tw) { dup = true; break; }
        if (dup) return;
        altWords.push_back(Cand{tw, L""});
      };
      for (uint32_t idx2 : av) {
        takeAlt(idx2);
        if (altWords.size() >= 3) break;
      }
      for (uint32_t idx2 : ap) {
        if (altWords.size() >= 3) break;
        takeAlt(idx2);
      }
    }
    if (!altWords.empty()) {
      size_t pos = all.size() < 6 ? all.size() : 6;
      for (auto& c : altWords) {
        all.insert(all.begin() + (ptrdiff_t)pos, c);
        ++pos;
      }
      // 插入后 all 可能超过 kMaxAll：从尾部截断（异切词已在前 6 个之后进入第一页）
      if (all.size() > (size_t)kMaxAll) all.resize((size_t)kMaxAll);
    }
  }
  // 【最终统一简体化】cur 阶段已经做过一次 ToSimp，但之后很多动态块（单字补页等）
  // 是直接拿 dict.bin 的词典原文（luna_pinyin 是繁体源）插进 all 的，漏掉了转换。
  // 用户反馈：cuole 的单字区第 8 位是「錯」而不是「错」。切页前对 all 再统一
  // ToSimp 一遍（繁体输出由 Xout 的 ToTradSh 负责），保证所有候选都是简体。
  if (sh && !sh->t2s.empty()) {
    for (auto& c : all) c.text = ToSimp(c.text);
  }



SlicePage(out);
}

// 按当前 page 从 all 切出这一屏的 9 个候选，并回填翻页信息。
// page 越界会被夹到有效范围（词串变短时天然收敛）。
void Engine::SlicePage(NysrfResp* out) {
  const int pages = PageCount();
  if (page < 0) page = 0;
  if (page >= pages) page = pages - 1;
  size_t b = (size_t)page * (size_t)kPageSize;
  if (b > all.size()) b = all.size();
  size_t e = b + (size_t)kPageSize;
  if (e > all.size()) e = all.size();
  cur.assign(all.begin() + b, all.begin() + e);
  // 兜底去重：同一个字（按简体）只保留第一次出现，避免候选里出现重复项。
  // 用户实测 si 的第 1 位和第 6 位都是「斯」。
  {
    std::vector<Cand> uniq;
    std::unordered_set<std::wstring> seen;
    uniq.reserve(cur.size());
    seen.reserve(cur.size());
    for (auto& c : cur) {
      const std::wstring key = ToSimp(c.text);
      if (!seen.insert(key).second) continue;
      uniq.push_back(c);
    }
    cur.swap(uniq);
  }
  // 页内定序：本页末尾两位留给符号（非汉字）候选。
  //
  // 用户要求"符号放至第一页的最后几个"。这件事必须在这一层做才准 —— 之前在 Build 里
  // 对全量候选做分组时，符号落位会被前面插入的候选顶掉**不定数量**的位次
  // （实测 er 差 1 位、my 差 2 位），靠 kHeadWords 补偿根本补不齐。
  // 这里是"切出这一屏"之后的最后一步，落位因此完全确定：前 7 个汉字词 -> 2 个符号
  // -> 其余汉字词 -> 其余符号（组内保持原顺序）。切换页也一视同仁。
  {
    std::vector<Cand> words, syms;
    words.reserve(cur.size());
    syms.reserve(cur.size());
    for (auto& c : cur) {
      bool hasCJK = false;
      for (wchar_t ch : c.text)
        if (ch >= 0x4E00 && ch <= 0x9FFF) { hasCJK = true; break; }
      (hasCJK ? words : syms).push_back(c);
    }
    // 【临时关闭】符号重排会重写 selCand，和 MoveSel/数字键的选中项打架：
    // 实测 keshi->选可->翻到第2页后按 ↓，sel 从 0 直接跳到 7 再倒着走。
    // 这是纯显示优化（符号放末尾），不应干扰选中语义，先关掉。
    static const bool kReorderSymbols = false;
    if (kReorderSymbols && !syms.empty() && cur.size() >= 2) {
      // 重排会改变下标，选中项得跟着它自己的候选走
      std::wstring keepSel;
      if (selCand >= 0 && selCand < (int)cur.size()) keepSel = cur[selCand].text;
      const size_t tail = (syms.size() >= 2) ? 2 : syms.size();
      const size_t room = (kPageSize > tail) ? (size_t)kPageSize - tail : 0;
      const size_t head = (words.size() > room) ? room : words.size();
      std::vector<Cand> merged;
      merged.reserve(cur.size());
      size_t wi = 0, si = 0;
      for (; wi < words.size() && wi < head; ++wi) merged.push_back(words[wi]);
      for (; si < syms.size() && si < tail; ++si) merged.push_back(syms[si]);
      for (; wi < words.size(); ++wi) merged.push_back(words[wi]);
      for (; si < syms.size(); ++si) merged.push_back(syms[si]);
      cur.swap(merged);
      if (!keepSel.empty()) {
        for (size_t i = 0; i < cur.size(); ++i)
          if (cur[i].text == keepSel) { selCand = (int)i; break; }
      }
    }
  }
  // 选中项夹进本页范围（翻页或改词之后候选数会变，可能越界）
  if (selCand < 0) selCand = 0;
  if (selCand >= (int)cur.size()) selCand = (int)cur.size() - 1;
  if (selCand < 0) selCand = 0;
  out->pageIndex = (DWORD)page;
  out->pageCount = (DWORD)pages;
  out->candTotal = (DWORD)all.size();
  out->selCand = (DWORD)selCand;
  CopyCands(out, cur, sh); // 候选显示与上屏同源转换（英文模式繁体无 CJK 不受影响）
}

std::vector<Cand> Engine::TestQuery(const char* pinyin) {
  Reset();
  int n = (int)strlen(pinyin);
  int wn = MultiByteToWideChar(CP_UTF8, 0, pinyin, n, nullptr, 0);
  std::wstring w(wn, 0);
  MultiByteToWideChar(CP_UTF8, 0, pinyin, n, &w[0], wn);
  raw = w;
  cursor = raw.size();
  composing = true;
  NysrfResp tmp;
  ZeroMemory(&tmp, sizeof(tmp));
  Build(&tmp);
  composing = false;
  return cur;
}
