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

// 撇号是硬边界；只在最后一段允许未打全的尾部字母
// needLookahead：无撇号的连写输入才开启"向前看"（显式撇号已经是用户的意图，不该改）。
void Engine::Segment(const std::wstring& s, std::vector<uint16_t>& seq, std::string& tail) const {
  const bool needLookahead = (s.find(L'\'') == std::wstring::npos);
  size_t start = 0;
  for (;;) {
    size_t q = s.find(L'\'', start);
    bool last = q == std::wstring::npos;
    std::wstring part = s.substr(start, last ? std::wstring::npos : q - start);
    size_t pos = 0;
    while (pos < part.size()) {
      size_t len = part.size() - pos;
      if (len > 6) len = 6;
      size_t found = 0;
      // 先做一次"向前看"：优先选这样一个音节长度 L —— 它能和**紧接着的下一个音节**
      // 一起构成词典里的某个词。贪心最长优先会把 sange 切成 [sang, e]（sang 也是合法
      // 音节），于是永远查不到"三个"；huangei 被切成 [huang, ei]，查不到"还给"。
      // 有了这一层，sange 会选 san|ge（三个）、huangei 会选 huan|gei（还给）。
      if (needLookahead && part.size() - pos >= 2) {
        // 【复合韵母保护】本段存在"可拆成两个合法音节"的完整音节（tian→ti+an、
        // dian→di+an、qian→qi+an、liang→li+ang）时，必须优先保留为一个音节；
        // 否则 lookahead 会为了让下两个音节能拼成词典词，让高频的 [ti,an]=提案 这类
        // 组合把 tian/dian 拆散，ian 韵母在切音层就丢了（§15：今天/明天/早点/多少钱一斤
        // 全卡这，语料再大也切不出）。sang 等不可拆（ang 不是独立音节），故不影响
        // sange→三个、huangei→还给、liangge→两个 的历史修正。
        bool pickedSyl = false;
        for (int L = (int)((part.size() - pos > 6) ? 6 : (part.size() - pos)); L >= 2; --L) {
          std::wstring cand = part.substr(pos, (size_t)L);
          if (sh->dict.SyllableId(cand) == 0xFFFF) continue;
          bool splitOk = false;
          for (int k = 1; k < L && (size_t)(L - k) <= 6; ++k) {
            if (sh->dict.SyllableId(cand.substr(0, k)) != 0xFFFF &&
                sh->dict.SyllableId(cand.substr((size_t)k)) != 0xFFFF) { splitOk = true; break; }
          }
          if (splitOk) {
            seq.push_back(sh->dict.SyllableId(cand));
            pos += (size_t)L;
            found = 1;
            pickedSyl = true;
            break;
          }
        }
        if (!pickedSyl) {
          // 在**所有**能"音节1 + 音节2 组成词典词"的切法里，挑**词频最高**的那个，
          // 而不是"最长音节优先 + 先命中先赢"。
          // 例：bange 的两条路是 bang|e（榜额，冷僻）和 ban|ge（半个，常用），
          // 按词频就会选后者；liangge 同理（里昂个 vs 两个）。
          // 词频相同时仍按音节更长优先，保持原来手感。
          int bestL = 0;
          uint32_t bestFreq = 0;
          for (int L = (int)((part.size() - pos > 6) ? 6 : (part.size() - pos)); L >= 1; --L) {
            uint16_t id1 = sh->dict.SyllableId(part.substr(pos, (size_t)L));
            if (id1 == 0xFFFF) continue;
            const size_t rest = part.size() - pos - (size_t)L;
            if (rest == 0) {
              // 这个音节正好到串尾：直接采用（否则 jintian 会被切成 jin|ti|an）。
              // 注意必须在这里就定下来，不能参与下面的词频比较 —— 提案(ti|an)虽然也是词，
              // 但"把剩下的串一次读成 tian"更符合意图。
              seq.push_back(id1);
              pos += (size_t)L;
              found = 1;
              break;
            }
            for (int M = 1; M <= 6 && (size_t)M <= rest; ++M) {
              uint16_t id2 = sh->dict.SyllableId(part.substr(pos + (size_t)L, (size_t)M));
              if (id2 == 0xFFFF) continue;
              std::vector<uint16_t> q{id1, id2};
              std::vector<uint32_t> hits;
              sh->dict.QueryExact(q, hits);
              for (uint32_t widx : hits) {
                const uint32_t f = sh->dict.Word(widx).freq;
                if (f > bestFreq) {
                  bestFreq = f;
                  bestL = L; // 更常用的词胜出；同频时保留更长的音节（循环从长到短）
                }
              }
            }
          }
          if (bestL > 0) {
            seq.push_back(sh->dict.SyllableId(part.substr(pos, (size_t)bestL)));
            pos += (size_t)bestL;
            found = 1;
          }
        }
      }
      if (found) continue;
      for (; len >= 1; --len) {
        uint16_t id = sh->dict.SyllableId(part.substr(pos, len));
        if (id != 0xFFFF) {
          seq.push_back(id);
          pos += len;
          found = 1;
          break;
        }
      }
      if (!found) {
        if (last)
          for (; pos < part.size(); ++pos) tail += (char)part[pos];
        break; // 非末段的残字：用户已显式切分，丢弃
      }
    }
    if (last) break;
    start = q + 1;
  }
}

// 第二条切分：主路径为保住 tian/dian 等复合韵母不拆音节；这里允许把其中一个
// 复合音节拆成两个合法音节，并挑拆开后能组成最高频词典词的那条。
bool Engine::SegmentAlt(const std::vector<uint16_t>& seq, std::vector<uint16_t>& alt) const {
  alt.clear();
  if (!sh || seq.empty()) return false;
  uint32_t bestFreq = 0;
  std::vector<uint16_t> best;
  for (size_t i = 0; i < seq.size(); ++i) {
    const std::wstring syl = sh->dict.SyllableText(seq[i]);
    for (size_t k = 1; k + 1 <= syl.size(); ++k) {
      const uint16_t a = sh->dict.SyllableId(syl.substr(0, k));
      const uint16_t b = sh->dict.SyllableId(syl.substr(k));
      if (a == 0xFFFF || b == 0xFFFF) continue;
      std::vector<uint16_t> pair{a, b};
      std::vector<uint32_t> hits;
      sh->dict.QueryExact(pair, hits);
      uint32_t freq = 0;
      for (uint32_t idx : hits)
        if (sh->dict.Word(idx).freq > freq) freq = sh->dict.Word(idx).freq;
      if (freq <= bestFreq) continue;
      bestFreq = freq;
      best = seq;
      best[i] = a;
      best.insert(best.begin() + (ptrdiff_t)i + 1, b);
    }
  }
  if (best.empty() || bestFreq == 0) return false;
  alt.swap(best);
  return true;
}

// 贪心最长词组拼接（ni hao shi jie → 你好世界）
// 把音节序列拼成一个"词典里没有、但由现有词接起来"的词（如 [wo,men,zai] -> 我们在）。
// 策略：从长到短找能精确匹配的子序列，取其中**最高频**的那个作为这一段。
// 注意别取 v[0]（词典顺序第一个）——它未必是常用字，拼出来可能是一串生僻字，
// 既不像话又会被生僻字过滤丢掉，表现为"什么都没出"。
std::wstring Engine::JoinPhrase(const std::vector<uint16_t>& seq) const {
  if (seq.empty() || !sh) return L"";
  std::wstring out;
  size_t pos = 0;
  while (pos < seq.size()) {
    size_t len = seq.size() - pos;
    if (len > 6) len = 6;
    bool found = false;
    for (; len >= 1; --len) {
      std::vector<uint16_t> sub(seq.begin() + pos, seq.begin() + pos + len);
      std::vector<uint32_t> v;
      sh->dict.QueryExact(sub, v);
      if (v.empty()) continue;
      uint32_t best = v[0];
      auto score = [&](uint32_t idx) {
        const DictWord& w = sh->dict.Word(idx);
        auto it = sh->boost.find(w.text);
        double s = (double)w.freq + (it == sh->boost.end() ? 0.0 : (double)it->second * 10000.0);
        // 【功能词偏置】与 BuildSentence 同口径（那边在 log 域 +FuncBonus；这边是原始词频域，
        // 用 +2500 对应）。**两处都必须加**：同一串会被这两条路径各产出一份，去重后留下的
        // 那一份若没加分就等于白加 —— 这正是"扫描 FuncBonus 0~30 毫无变化"的真正原因。
        static const wchar_t* const kF[] = {
            L"的", L"了", L"吧", L"是", L"在", L"吗", L"呢", L"啊", L"呀", L"嘛", L"着", L"过",
            L"得", L"地", L"就", L"都", L"也", L"很", L"太", L"还", L"再", L"又", L"不", L"没",
            L"和", L"跟", L"被", L"让", L"给", L"到", L"说", L"去", L"来", L"看", L"吃",
            L"走", L"好", L"要", L"会", L"能", L"有", L"我", L"你", L"他", L"她", L"们", L"这",
            L"那", L"个", L"热"};
        const std::wstring t = ToSimp(w.text);
        for (const wchar_t* f : kF)
          if (t == f) {
            s += 2500.0;
            break;
          }
        return s;
      };
      for (uint32_t idx : v) {
        const double sa = score(idx), sb = score(best);
        if (sa > sb) best = idx;
        else if (sa == sb && sh->dict.Word(idx).minCharFreq > sh->dict.Word(best).minCharFreq)
          best = idx;
      }
      out += sh->dict.Word(best).text;
      pos += len;
      found = true;
      break;
    }
    if (!found) return L"";
  }
  return out;
}

// 把 raw 按音节分组显示（音节间补 '），同时换算出 cursor 落在显示串里的位置。
// dispCursor 必须用这个换算：直接拿 raw 的下标去切显示串，会因为补出来的 ' 而错位。
std::wstring Engine::GroupDisplay(size_t* dispCursor) const {
  const size_t kNoPos = (size_t)-1;
  size_t cur = kNoPos;
  if (!sh || !sh->dict.Loaded()) {
    if (dispCursor) *dispCursor = cursor < raw.size() ? cursor : raw.size();
    return raw;
  }
  std::wstring out;
  size_t pos = 0;
  bool first = true;
  bool lastWasSep = false; // 上一块是不是 raw 里自带的 '
  // 整串都是缩写（没有任何一段是合法音节）时不补撇号：缩写字之间没有真实音节边界，
  // 补上 ' 会让人误以为分成了几个音节 —— 敲 dsd 却显示成 d's'd 就是这样。
  bool anyValid = false;
  for (size_t p = 0; p < raw.size();) {
    if (raw[p] == L'\'') {
      ++p;
      continue;
    }
    size_t len = raw.size() - p;
    if (len > 6) len = 6;
    size_t found = 0;
    for (; len >= 1; --len) {
      if (sh->dict.SyllableId(raw.substr(p, len)) != 0xFFFF) {
        found = len;
        break;
      }
    }
    if (found) anyValid = true;
    p += found ? found : 1;
  }
  while (pos < raw.size()) {
    size_t len = raw.size() - pos;
    if (len > 6) len = 6;
    size_t found = 0;
    for (; len >= 1; --len) {
      if (sh->dict.SyllableId(raw.substr(pos, len)) != 0xFFFF) {
        found = len;
        break;
      }
    }
    if (!found) found = 1;
    // raw 里本来就打出来的 ' 会作为一个单字符块出现：它本身就是分隔符，
    // 前后都不能再补 ' —— 否则 xi'an 会显示成 xi''an（这是原来的显示 bug）。
    const bool rawSep = (raw[pos] == L'\'');
    // 【用户要求】不再自动补撇号 —— 连写就该显示成连写（参考搜狗：音节边界靠高亮/下划线
    // 表达，不用撇号）。用户**自己打的**撇号仍然原样保留（它作为单独一块被 append 下去，
    // 见下面 out.append）。
    (void)rawSep;
    (void)lastWasSep;
    first = false;
    lastWasSep = rawSep;
    // 光标落在本音节起点（或更靠前）：记在刚补的分隔符之后
    if (cur == kNoPos && cursor <= pos) cur = out.size();
    out.append(raw, pos, found);
    // 光标落在本音节内部
    if (cur == kNoPos && cursor <= pos + found) cur = out.size() - (pos + found - cursor);
    pos += found;
  }
  if (cur == kNoPos) cur = out.size(); // 光标在串尾
  if (dispCursor) *dispCursor = cur;
  return out;
}
