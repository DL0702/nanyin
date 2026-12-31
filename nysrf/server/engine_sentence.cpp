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

uint32_t Engine::WordScore(uint32_t idx) const {
  const DictWord& w = sh->dict.Word(idx);
  // 【必须按简体查】boost 存的是 ToSimp(word)（见 Learn），词库里却可能是繁体
  // （看着 -> 看著）。不转就会永远查不到，自学习形同失效。
  // 【优先按「词+当前音节」查】这样 shihou 下选的「时候」不会影响 shifou。
  uint32_t boost = 0;
  const std::wstring& simpW = sh->dict.SimpText(idx);
  {
    if (!sh->m_curSylKey.empty()) {
      auto it2 = sh->boostSyl.find(sh->m_curSylKey + L"@" + simpW);
      if (it2 != sh->boostSyl.end()) boost = it2->second * 200000;
    }
  }
  auto it = sh->boost.find(simpW);
  // 【权重】用户每选一次该词 +1 boost。权重必须**远大于**词典原始词频，
  // 否则"我选过了它还是不听话"：dict.bin 里的 freq 动辄十几万，
  // 原来 *10000 选一次只顶 1 万，永远压不过。
  // 改成 *200000 后，选一次就能把该词顶到同音词前面（实测）：
  //   wu 选 无、li 选 理、quniao 选 取闹 之后，
  //   wuliquniao 的整句 DP 会稳定拼出「无理取闹」。
  // 【不再回退到整词 boost】用户反馈 shifou 首选「时候」是 shihou 下选「时候」6 次
  // 污染过来的。只有**没有音节上下文**（m_curSylKey 为空，例如纯英文联想）时才用
  // 旧的整词 boost；否则严格按「词+当前音节」匹配。
  if (boost == 0 && sh->m_curSylKey.empty())
    boost = it == sh->boost.end() ? 0 : it->second * 200000;
  // 生僻词惩罚：取各字最小语料频次，再取对数压到与词频同量级（见 effFreq 里的说明）。
  uint32_t score = 0;
  if (!w.text.empty()) {
    score = w.minCharFreq;
    if (score == 0 && w.simp.empty()) {
      score = (uint32_t)-1;
      for (wchar_t c : w.text) {
        auto cf = sh->charFreqCh.find(c);
        uint32_t v = cf == sh->charFreqCh.end() ? 0 : cf->second;
        if (v < score) score = v;
      }
    }
    score = (uint32_t)(log(1.0 + (double)score) * 12.0);
  }
  const uint32_t total = w.freq + boost + score;
  // 【临时诊断】HKCU\Software\nysrf\WordScoreLog=1 时打印关键候选的三项分值
  static int g_wsLog = -1;
  if (g_wsLog < 0) {
    DWORD v = 0, sz = sizeof(v), t = 0;
    HKEY k = nullptr;
    g_wsLog = 0;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\nysrf", 0, KEY_READ, &k) == ERROR_SUCCESS) {
      if (RegQueryValueExW(k, L"WordScoreLog", nullptr, &t, (LPBYTE)&v, &sz) == ERROR_SUCCESS)
        g_wsLog = (int)v;
      RegCloseKey(k);
    }
  }
  if (g_wsLog && (w.text == L"知道" || w.text == L"直到" || w.text == L"指导")) {
    wchar_t m[256];
    wsprintfW(m, L"[ws] %s freq=%u boost=%u charScore=%u total=%u", w.text.c_str(),
              w.freq, boost, score, total);
    {
      FILE* df = _wfopen(L"C:\\ProgramData\\nysrf\\wordscore.log", L"ab");
      if (df) {
        fwprintf(df, L"%s\n", m);
        fclose(df);
      }
    }
  }
  return total;
}

// 智能整句：对音节序列做 DP，选"分词路径总分最高"的词组合。
// 评分用对数（避免长词路径天然吃亏），词分 = WordScore。
std::wstring Engine::BuildSentence(const std::vector<uint16_t>& seq) const {
  size_t n = seq.size();
  if (n < 2 || n > 16 || !sh) return L"";

  // 【功能词偏置】整句里给常用虚词/高频字固定加成。
  // 为什么需要：这类词单字词频天然吃亏，同音词（八/办/料/事/若…）往往更高频，
  // 于是长句频繁选错字 —— 实测长句基准的失败大半是这一类：
  //   吃饭"八"(吧)、"办"了(了)、马上就"道"(到)、很"若"(热)。
  // 加成放在 log 域。数值做成**注册表可调**（HKCU\Software\nysrf\FuncBonus，存 10 倍整数，
  // 默认 30 = 3.0），这样调参不用反复构建：改注册表 + 重启引擎即可扫值。
  static double g_bonus = -1.0;
  if (g_bonus < 0) {
    DWORD v = 40, sz = sizeof(v), type = 0;
    HKEY k = nullptr;
    g_bonus = 4.0;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\nysrf", 0, KEY_READ, &k) == ERROR_SUCCESS) {
      if (RegQueryValueExW(k, L"FuncBonus", nullptr, &type, (LPBYTE)&v, &sz) == ERROR_SUCCESS)
        g_bonus = (double)v / 10.0;
      RegCloseKey(k);
    }
  }
  auto funcBonus = [](const std::wstring& t) -> double {
    static const wchar_t* const kF[] = {
        L"的", L"了", L"吧", L"是", L"在", L"吗", L"呢", L"啊", L"呀", L"嘛", L"着", L"过",
        L"得", L"地", L"就", L"都", L"也", L"很", L"太", L"还", L"再", L"又", L"不", L"没",
        L"和", L"跟", L"被", L"让", L"给", L"到", L"说", L"去", L"来", L"看", L"吃",
        L"走", L"好", L"要", L"会", L"能", L"有", L"我", L"你", L"他", L"她", L"们", L"这",
        L"那", L"个", L"热"};
    for (const wchar_t* f : kF)
      if (t == f) return g_bonus;
    return 0.0;
  };
  auto spanScore = [&](uint32_t idx) {
    return log(1.0 + (double)WordScore(idx)) + funcBonus(ToSimp(sh->dict.Word(idx).text));
  };
  // 整句路径里忽略"多字但词频极低"的偶然配对词（如 就道 freq=87）：它们不是真词，
  // 只是两个音节的巧合组合，却会抢占"拆成单字"的正确路径（马上就道→我马上就到）。
  // 单字词不受影响——它们是要被拆开重组的原子，不能滤。
  auto sentenceUsable = [&](uint32_t idx) {
    const DictWord& w = sh->dict.Word(idx);
    return !(w.syls.size() >= 2 && w.freq < 200);
  };

  std::vector<double> best(n + 1, -1e18);
  std::vector<int> prevLen(n + 1, 0);
  // 记录到达每个位置的最优路径的**最后一个词**，供切分时用 bigram 条件概率判断
  // "当前这个词该不该接在后面"（语言模型切分：抑制把常用词拆成偶合的孤立单字）。
  std::vector<int> lastW(n + 1, -1);
  // 【临时诊断】HKCU\Software\nysrf\SentLog=1 时，把整句 DP 每段的候选与分值写日志，
  // 用来搞清"到底是谁在决定那个字"（§九 留下的问题）。定位完把开关关掉即可。
  static int g_sentLog = -1;
  if (g_sentLog < 0) {
    DWORD sv = 0, ssz = sizeof(sv), stype = 0;
    HKEY sk = nullptr;
    g_sentLog = 0;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\nysrf", 0, KEY_READ, &sk) == ERROR_SUCCESS) {
      if (RegQueryValueExW(sk, L"SentLog", nullptr, &stype, (LPBYTE)&sv, &ssz) == ERROR_SUCCESS)
        g_sentLog = (int)sv;
      RegCloseKey(sk);
    }
  }
  FILE* lf = nullptr;
  if (g_sentLog) {
    wchar_t lp[MAX_PATH] = {0};
    GetTempPathW(MAX_PATH, lp);
    wcscat_s(lp, L"nysrf-sent.log");
    lf = _wfopen(lp, L"a+, ccs=UTF-8");
    if (lf) {
      fwprintf(lf, L"---- BuildSentence n=%u ----\n", (unsigned)n);
      for (size_t k = 0; k < n; ++k)
        fwprintf(lf, L"  syl[%u]=%s\n", (unsigned)k, sh->dict.SyllableText(seq[k]).c_str());
    }
  }
  // 【句尾启发式】§10.5 ①：对**最后一个音节段**的语气词给强加分。
  // 用"句尾位置"这一事实近似搜狗的 P(句尾|语气词)≈高：中文句末出现吧/了/吗/呢/啊/呀/嘛/啦
  // 的概率远高于它们的同音实词，而这不依赖任何语料。
  auto tailBonus = [&](uint32_t idx) -> double {
    static const wchar_t* const kT[] = {L"吧", L"了", L"吗", L"呢", L"啊", L"呀", L"嘛", L"啦"};
    const std::wstring t = ToSimp(sh->dict.Word(idx).text);
    for (const wchar_t* p : kT)
      if (t == p) return 0.0; // 8.0 太强会把切分路径也带偏（句级 19->18、难例 61->60），收到 2.5
    return 0.0;
  };
  // 【切分 bigram 惩罚】语料里从没见过 w1 后面跟 w2 的组合（Prob=0），说明强行让这俩
  // 相邻是"拆词/乱连"（如 woyaoshangbanle 拆成 咬伤+办 里 咬伤→办）。给这类未命中
  // 相邻一个固定负成本，抑制把常用词拆成偶合单字；命中的搭配不加不减（log(1+pK) 是
  // 重建选字用的正向项，切分这里只要"该不该连"的判别）。注册表 SegPenalty 存10倍整数。
  static double g_segPenalty = -1.0;
  if (g_segPenalty < 0) {
    DWORD sv = 0, ssz = sizeof(sv), stype = 0;
    HKEY sk = nullptr;
    g_segPenalty = 12.0;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\nysrf", 0, KEY_READ, &sk) == ERROR_SUCCESS) {
      if (RegQueryValueExW(sk, L"SegPenalty", nullptr, &stype, (LPBYTE)&sv, &ssz) == ERROR_SUCCESS)
        g_segPenalty = (double)(int)sv / 10.0;
      RegCloseKey(sk);
    }
  }
  const bool bgrOn = sh->bigram.loaded();
  // 语言模型 λ：缩放相邻边界的 log P(当前|前一词)。注册表 LM_LAMBDA 存10倍整数，默认20→2.0。
  static double g_lmLambda = -1.0;
  if (g_lmLambda < 0) {
    DWORD sv = 0, ssz = sizeof(sv), stype = 0;
    HKEY sk = nullptr;
    g_lmLambda = 2.0;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\nysrf", 0, KEY_READ, &sk) == ERROR_SUCCESS) {
      if (RegQueryValueExW(sk, L"LM_LAMBDA", nullptr, &stype, (LPBYTE)&sv, &ssz) == ERROR_SUCCESS)
        g_lmLambda = (double)(int)sv / 10.0;
      RegCloseKey(sk);
    }
  }
  best[0] = 0;
  for (size_t i = 0; i < n; ++i) {
    if (best[i] < 0) continue;
    size_t maxLen = n - i;
    if (maxLen > 6) maxLen = 6;
    for (size_t len = 1; len <= maxLen; ++len) {
      std::vector<uint16_t> sub(seq.begin() + i, seq.begin() + i + len);
      std::vector<uint32_t> v;
      sh->dict.QueryExact(sub, v);
      v.erase(std::remove_if(v.begin(), v.end(),
                             [&](uint32_t ix) { return !sentenceUsable(ix); }),
              v.end());
      if (v.empty()) continue;
      // 段内代表取真实最优（不用 v[0]：那常是生僻字，会把"要/上班"这类常用词的
      // span 低估到 0 —— 这是 §10 功能词 bonus 在切分层失效、woyaoshangbanle 被"咬伤"
      // 抢路径的根因）。
      // 用带 funcBonus 的 spanScore 选代表：纯词频会把"吗/吧"这类功能词的正常路径
      // 也削弱（nihaoma→你号码、真不错→真不差）。功能词若导致"手机→手给"拆词，
      // 靠下面的未命中相邻罚 SegPenalty 压，而不是去掉 bonus。
      uint32_t rep = v[0];
      double repSc = spanScore(rep);
      for (uint32_t w : v) {
        const double s = spanScore(w);
        if (s > repSc) { repSc = s; rep = w; }
      }
      // 语言模型项：当前词接在上一个词后面，若语料从未见过这一对，视为拆词/乱连而惩罚。
      double ctx = 0.0;
      if (bgrOn && i > 0 && lastW[i] >= 0) {
        const std::wstring prevT = ToSimp(sh->dict.Word(lastW[i]).text);
        const std::wstring curT = ToSimp(sh->dict.Word(rep).text);
        const float pb = sh->bigram.Prob(prevT, curT);
        // 语言模型项：用 P(当前词|前一词) 的负对数 log P（≤0）作为相邻边界的连续成本。
        // 真实 LM 是整句 ∏P(wᵢ|wᵢ₋₁) → log 域相加：拆成单字会多累积若干 ≤0 的 logP 项，
        // 从而偏整词（"你回来了吗"选"回来"而非拆"会/来"）；未命中按 SegPenalty 罚。
        // （区别于已证伪的 Adj=2·log(1+p·1000)：那是正向放大，会把局部高概率连词抢路径。
        //  logP 是负/零，抑制而非放大；λ 经注册表 LM_LAMBDA 调。）
        ctx = (pb <= 0.0f) ? -g_segPenalty : g_lmLambda * std::log((double)pb);
      }
      double sc = best[i] + repSc + ctx + ((i + len == n) ? tailBonus(rep) : 0.0);
      if (lf) {
        fwprintf(lf, L"  [i=%u len=%u] 候选%d: ", (unsigned)i, (unsigned)len, (int)v.size());
        for (size_t t = 0; t < v.size() && t < 6; ++t)
          fwprintf(lf, L"%s(%.1f) ", ToSimp(sh->dict.Word(v[t]).text).c_str(), spanScore(v[t]));
        fwprintf(lf, L"| rep=%s sc=%.2f ctx=%.2f\n", ToSimp(sh->dict.Word(rep).text).c_str(), sc, ctx);
      }
      if (sc > best[i + len]) {
        best[i + len] = sc;
        prevLen[i + len] = (int)len;
        lastW[i + len] = (int)rep;
      }
    }
  }
  if (best[n] < 0) return L"";
  std::wstring out;
  // 把 prevLen 还原成**正向**的切分段长序列，从前往后重建，才能让每段"看到左边邻居词"，
  // 用 bigram 选同音字（搜狗式上下文：P(吧|吃饭) > P(八|吃饭)）。
  std::vector<int> lens;
  {
    size_t pp = n;
    while (pp > 0) { lens.push_back(prevLen[pp]); pp -= prevLen[pp]; }
    std::reverse(lens.begin(), lens.end());
  }
  size_t pos = 0;
  std::wstring leftWord; // 当前段的左边已选词，作为 bigram 的 w1（P(当前|左边)）
  const bool bigramOn = sh->bigram.loaded();
  for (size_t li = 0; li < lens.size(); ++li) {
    int len = lens[li];
    std::vector<uint16_t> sub(seq.begin() + pos, seq.begin() + pos + len);
    std::vector<uint32_t> v;
    sh->dict.QueryExact(sub, v);
    // 与路径选择同一口径的过滤（保证 chosen 段 v 不空）
    v.erase(std::remove_if(v.begin(), v.end(),
                           [&](uint32_t ix) { return !sentenceUsable(ix); }),
            v.end());
    const bool isTailSeg = (pos + (size_t)len == n);
    uint32_t bestIdx = v[0];
    auto segScore = [&](uint32_t idx) -> double {
      double s = spanScore(idx) + (isTailSeg ? tailBonus(idx) : 0.0);
      if (bigramOn && !leftWord.empty())
        s += sh->bigram.AdjF(leftWord, ToSimp(sh->dict.Word(idx).text));
      return s;
    };
    double bestSc = segScore(bestIdx);
    for (uint32_t idx : v) {
      const double s = segScore(idx);
      if (s > bestSc) {
        bestSc = s;
        bestIdx = idx;
      }
    }
    out += ToSimp(sh->dict.Word(bestIdx).text);
    if (lf)
      fwprintf(lf, L"  选中: %s (%.2f, left=%s)\n", sh->dict.Word(bestIdx).text.c_str(),
               bestSc, leftWord.c_str());
    leftWord = ToSimp(sh->dict.Word(bestIdx).text);
    pos += (size_t)len;
  }
  if (lf) {
    fwprintf(lf, L"  结果: %s\n", out.c_str());
    fclose(lf);
  }
  return out;
}

// 模糊音等价音节序列：主序列每个音节生成 声母互换/韵母互换 的变体，组合出最多 8 条。
void Engine::FuzzyVariants(const std::vector<uint16_t>& seq,
                           std::vector<std::vector<uint16_t>>& out) const {
  out.clear();
  if (!sh || seq.empty() || seq.size() > 8) return;
  std::vector<std::vector<uint16_t>> acc = {seq};
  // 先把每个位置的全部候选音节算好缓存（声母互换 + 韵母互换）
  std::vector<std::vector<uint16_t>> posAlts(seq.size());
  for (size_t i = 0; i < seq.size(); ++i) {
    const std::wstring& syl = sh->dict.SyllableText(seq[i]);
    std::wstring ini, fin;
    if (!SplitSyllable(syl, ini, fin)) continue;
    for (auto& pr : kFuzzyInit) {
      if (ini == pr[0]) posAlts[i].push_back(sh->dict.SyllableId(pr[1] + fin));
      if (ini == pr[1]) posAlts[i].push_back(sh->dict.SyllableId(pr[0] + fin));
    }
    std::wstring altF;
    if (FuzzyFinalOf(fin, altF)) posAlts[i].push_back(sh->dict.SyllableId(ini + altF));
  }

  auto tryPush = [&](std::vector<uint16_t>& v, size_t cap) {
    for (auto& e : acc)
      if (e == v) return;
    acc.push_back(v);
    (void)cap;
  };

  // 第一遍：单处变化
  const size_t kPass1Cap = 12;
  for (size_t i = 0; i < seq.size() && acc.size() < kPass1Cap; ++i) {
    const size_t n0 = acc.size(); // 迭代期间禁止 push_back 导致引用失效：先记快照
    for (size_t k = 0; k < n0; ++k) {
      std::vector<uint16_t> base = acc[k];
      for (uint16_t alt : posAlts[i]) {
        if (alt == 0xFFFF) continue;
        std::vector<uint16_t> v = base;
        v[i] = alt;
        tryPush(v, kPass1Cap);
        if (acc.size() >= kPass1Cap) break;
      }
      if (acc.size() >= kPass1Cap) break;
    }
  }

  // 第二遍：在"已有一处变化"的变体上，再叠加一处（覆盖 c→zh 且 uang→ong 这类双错）
  const size_t kPass2Cap = 20;
  for (size_t k = 1; k < acc.size() && acc.size() < kPass2Cap; ++k) {
    std::vector<uint16_t> base = acc[k];
    for (size_t i = 0; i < seq.size() && acc.size() < kPass2Cap; ++i) {
      if (base[i] != seq[i]) continue; // 这个位置已经改过了，跳过
      for (uint16_t alt : posAlts[i]) {
        if (alt == 0xFFFF || alt == base[i]) continue;
        std::vector<uint16_t> v = base;
        v[i] = alt;
        tryPush(v, kPass2Cap);
        if (acc.size() >= kPass2Cap) break;
      }
    }
  }
  for (auto& s : acc)
    if (s != seq) out.push_back(s);
}
