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

bool EngineLoadShared(EngineShared* sh, const std::wstring& dataDir) {
  if (!sh) return false;
  const std::wstring dictPath = dataDir + L"\\dict.bin";
  const std::wstring userDictPath = (UserDataDir().empty() ? dataDir : UserDataDir()) + L"\\userdict.txt";
  const std::wstring charFreqPath = dataDir + L"\\charfreq.txt";
  const std::wstring enWordsPath = dataDir + L"\\enwords.txt";
  sh->userDictPath = userDictPath;
  sh->boost.clear();
  sh->charFreq.clear();
  FILE* f = _wfopen(userDictPath.c_str(), L"rb");
  if (f) {
    std::string all;
    char buf[4096];
    size_t n;
    while ((n = fread(buf, 1, sizeof(buf), f)) > 0) all.append(buf, n);
    fclose(f);
    int wlen = MultiByteToWideChar(CP_UTF8, 0, all.data(), (int)all.size(), nullptr, 0);
    std::wstring w(wlen, 0);
    MultiByteToWideChar(CP_UTF8, 0, all.data(), (int)all.size(), &w[0], wlen);
    size_t pos = 0;
    while (pos <= w.size()) {
      size_t eol = w.find(L'\n', pos);
      std::wstring line = w.substr(pos, eol == std::wstring::npos ? std::wstring::npos : eol - pos);
      if (eol == std::wstring::npos) break;
      pos = eol + 1;
      size_t tab = line.find(L'\t');
      if (tab == std::wstring::npos) continue;
      const std::wstring w0 = line.substr(0, tab);
      const std::wstring rest = line.substr(tab + 1);
      // 新格式：词\t音节key\t次数（音节key 形如 "401,119"）
      // 旧格式：词\t次数
      size_t tab2 = rest.find(L'\t');
      if (tab2 != std::wstring::npos) {
        const std::wstring syl = rest.substr(0, tab2);
        const uint32_t cnt = (uint32_t)_wtoi(rest.substr(tab2 + 1).c_str());
        sh->boost[w0] = cnt;                       // 兼容旧字段
        if (!syl.empty() && cnt > 0) sh->boostSyl[syl + L"@" + w0] = cnt;
      } else {
        sh->boost[w0] = (uint32_t)_wtoi(rest.c_str());
      }
    }
  }
  // 语料字频（word\tcount，单字），词分值取各字最小频次
  f = _wfopen(charFreqPath.c_str(), L"rb");
  if (f) {
    std::string all;
    char buf[65536];
    size_t n;
    while ((n = fread(buf, 1, sizeof(buf), f)) > 0) all.append(buf, n);
    fclose(f);
    int wlen = MultiByteToWideChar(CP_UTF8, 0, all.data(), (int)all.size(), nullptr, 0);
    std::wstring w(wlen, 0);
    MultiByteToWideChar(CP_UTF8, 0, all.data(), (int)all.size(), &w[0], wlen);
    size_t pos = 0;
    while (pos <= w.size()) {
      size_t eol = w.find(L'\n', pos);
      std::wstring line = w.substr(pos, eol == std::wstring::npos ? std::wstring::npos : eol - pos);
      if (eol == std::wstring::npos) break;
      pos = eol + 1;
      size_t tab = line.find(L'\t');
      if (tab == std::wstring::npos) continue;
      sh->charFreq[line.substr(0, tab)] = (uint32_t)_wtoi(line.substr(tab + 1).c_str());
    }
  }
  // 【读音常用度】readingrank.txt：字<TAB>音节<TAB>排名（0 = 该字最常用读音）
  // 由 pypinyin 生成。用途见 engine.h 里 readingRank 的注释：
  // 多音字的整字字频会被算到罕见读音上（见 xian、混 gun、碎 cui…），
  // 这里给非首读音按排名降权，让「常用的排前面」而不是把罕见读音拉黑。
  sh->readingRank.clear();
  {
    const std::wstring rp = dataDir + L"\\readingrank.txt";
    FILE* rf = _wfopen(rp.c_str(), L"rb");
    if (rf) {
      std::string all;
      char buf[65536];
      size_t n;
      while ((n = fread(buf, 1, sizeof(buf), rf)) > 0) all.append(buf, n);
      fclose(rf);
      int wlen = MultiByteToWideChar(CP_UTF8, 0, all.data(), (int)all.size(), nullptr, 0);
      std::wstring w(wlen, 0);
      if (wlen > 0) MultiByteToWideChar(CP_UTF8, 0, all.data(), (int)all.size(), &w[0], wlen);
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
        if (t2 == std::wstring::npos) continue;
        const std::wstring ch = line.substr(0, t1);
        const std::wstring syl = line.substr(t1 + 1, t2 - t1 - 1);
        const uint32_t rank = (uint32_t)_wtoi(line.substr(t2 + 1).c_str());
        if (!ch.empty() && !syl.empty())
          sh->readingRank[ch + L"@" + syl] = rank;
      }
    }
  }
  // 英文候选词表：word<TAB>count，按词频降序；# 开头是注释。
  // 缺这个文件只是没有英文联想，不影响其它功能，所以不当作错误。
  sh->enWords.clear();
  ReadTsv(enWordsPath, &sh->enWords);
  // 繁->简：逐字表 + 词组表。词组表优先（消歧），最长 10 字。
  sh->t2s.clear();
  sh->t2sPhrases.clear();
  sh->t2sMaxLen = 0;
  {
    // 逐字表：ReadMap2 给的是 wstring key，这里收成 wchar_t -> wchar_t
    std::unordered_map<std::wstring, std::wstring> tmp;
    ReadMap2(dataDir + L"\\t2s.txt", &tmp);
    for (auto& kv : tmp)
      if (kv.first.size() == 1 && !kv.second.empty()) sh->t2s[kv.first[0]] = kv.second[0];
  }
  ReadMap2(dataDir + L"\\t2s_phrases.txt", &sh->t2sPhrases);
  for (auto& kv : sh->t2sPhrases)
    if (kv.first.size() > sh->t2sMaxLen) sh->t2sMaxLen = kv.first.size();

  // 简->繁：输出层转换用（属性设置「简体/繁体」）。缺文件只是没有繁体输出，不算错误。
  sh->s2t.clear();
  sh->s2tPhrases.clear();
  sh->s2tMaxLen = 0;
  {
    std::unordered_map<std::wstring, std::wstring> tmp;
    ReadMap2(dataDir + L"\\s2t.txt", &tmp);
    for (auto& kv : tmp)
      if (kv.first.size() == 1 && !kv.second.empty()) sh->s2t[kv.first[0]] = kv.second[0];
  }
  ReadMap2(dataDir + L"\\s2t_phrases.txt", &sh->s2tPhrases);
  for (auto& kv : sh->s2tPhrases)
    if (kv.first.size() > sh->s2tMaxLen) sh->s2tMaxLen = kv.first.size();

  // 字频表也是繁体语料，而词库里的简体字（国/与/发…）在语料里几乎没有词频，
  // "生僻字惩罚"因此误伤简体词 —— 实测 `gj` 里 国家 被 公家 压到 90 名之外
  // （charFreq[国]≈0，而 公/家 繁简同形不受影响）。
  // 这里把每个繁体字的频次补记到它的简体形上（取较大值，避免重复累加）。
  {
    std::vector<std::pair<std::wstring, uint32_t>> add;
    for (auto& kv : sh->charFreq) {
      if (kv.first.size() != 1) continue;
      auto it = sh->t2s.find(kv.first[0]);
      if (it == sh->t2s.end() || it->second == kv.first[0]) continue;
      add.emplace_back(std::wstring(1, it->second), kv.second);
    }
    for (auto& a : add) { // 收集完再改，避免边迭代边插入
      uint32_t& slot = sh->charFreq[a.first];
      if (a.second > slot) slot = a.second;
    }
  }
  if (!sh->dict.Load(dictPath.c_str())) return false;

  // 词级 bigram：data/bigram.bin（语料统计）+ 用户学习叠加 user_bigram.bin（越用越准）。
  // 缺 bigram 则整句退化为"无上下文"（不劣化）。λ 存 100 倍整数，注册表可调。
  sh->userBigramPath = (UserDataDir().empty() ? dataDir : UserDataDir()) + L"\\user_bigram.bin";
  sh->bigram.Load((dataDir + L"\\bigram.bin").c_str());
  sh->bigram.LoadUser(sh->userBigramPath);
  {
    DWORD lv = 0, sz = sizeof(lv), type = 0;
    HKEY k = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\nysrf", 0, KEY_READ, &k) == ERROR_SUCCESS) {
      if (RegQueryValueExW(k, L"BigramLambda", nullptr, &type, (LPBYTE)&lv, &sz) == ERROR_SUCCESS)
        sh->bigram.SetLambda((double)lv / 100.0);
      RegCloseKey(k);
    }
  }

  // 补充词表 data/extra.txt：词<TAB>拼音（空格分隔的音节）<TAB>词频。
  // 补词库源的缺口 —— luna_pinyin + CC-CEDICT 没有"做过 / 说了 / 好的"这类高频组合，
  // 用户也可以自己往里加词。音节必须都已在词库里，否则跳过该行。
  LoadWordList(dataDir + L"\\extra.txt", &sh->dict, nullptr);

  // u 模式（拆字）数据：<部件拼音>\t<汉字>\t<频次>，由 tools/gen-chaizi 生成
  {
    FILE* cf = _wfopen((dataDir + L"\\chaizi.txt").c_str(), L"rb");
    if (cf) {
      std::string all;
      char cb[65536];
      size_t cn;
      while ((cn = fread(cb, 1, sizeof(cb), cf)) > 0) all.append(cb, cn);
      fclose(cf);
      int wl = MultiByteToWideChar(CP_UTF8, 0, all.data(), (int)all.size(), nullptr, 0);
      std::wstring cw(wl, 0);
      if (wl > 0) MultiByteToWideChar(CP_UTF8, 0, all.data(), (int)all.size(), &cw[0], wl);
      size_t pos = 0;
      size_t added = 0;
      while (pos < cw.size()) {
        size_t eol = cw.find(L'\n', pos);
        if (eol == std::wstring::npos) eol = cw.size();
        std::wstring line = cw.substr(pos, eol - pos);
        pos = eol + 1;
        if (line.empty() || line[0] == L'#') continue;
        size_t t1 = line.find(L'\t');
        if (t1 == std::wstring::npos) continue;
        size_t t2 = line.find(L'\t', t1 + 1);
        std::wstring key = line.substr(0, t1);
        std::wstring ch;
        std::wstring comp;
        std::wstring ownComp;
        if (t2 == std::wstring::npos) {
          ch = line.substr(t1 + 1);
        } else {
          // 格式：<拼音>	<汉字>	<频次>	<部件>
          ch = line.substr(t1 + 1, t2 - t1 - 1);
          size_t t3 = line.find(L'\t', t2 + 1);
          if (t3 != std::wstring::npos) {
            size_t t4 = line.find(L'\t', t3 + 1);
            comp = line.substr(t3 + 1, t4 == std::wstring::npos ? std::wstring::npos : t4 - t3 - 1);
            if (t4 != std::wstring::npos) ownComp = line.substr(t4 + 1);
          }
        }
        if (key.empty() || ch.empty()) continue;
        // 同时按「带空格」和「去掉空格」两种键登记：
        // 用户打 umumu（无空格）和 u mu mu 都要能查到。
        std::wstring flat;
        for (wchar_t c : key) if (c != L' ' && c != L'\t') flat += c;
        for (const std::wstring& k : {key, flat}) {
          if (k.empty()) continue;
          auto& vec = sh->chaizi[k];
          bool dup = false;
          for (auto& x : vec) if (x == ch) { dup = true; break; }
          if (!dup) vec.push_back(ch);
          if (!comp.empty()) sh->chaiziComp[k] = comp;   // 两种键（带/不带空格）都登记部件
          // 只登记「多部件」的拆分：单部件条目（xiang\t相\t…\t相）会把
          // 相->木目 覆盖成 相->相，导致候选右侧什么都不显示。
          if (ownComp.size() > 1 && !ch.empty()) sh->chaiziOwn[ch[0]] = ownComp;
          ++added;
        }
      }
      // 加载统计留给启动日志（引擎这边没有 NysrfDbgLog）
      (void)added;
    }
  }

  // 词库错误读音黑名单（data/badpinyin.txt）：<字>\t<错误音节>\t<注释>
  // dict.bin 来自 luna_pinyin 繁体源，会把 碎 挂到 cui、洒 挂到 cui/xian、衰 挂到 cui，
  // 于是打 cui 首选出现「碎」。这里加载黑名单，出候选时跳过这些组合。
  {
    FILE* bf = _wfopen((dataDir + L"\\badpinyin.txt").c_str(), L"rb");
    if (bf) {
      std::string all;
      char cb[8192];
      size_t cn;
      while ((cn = fread(cb, 1, sizeof(cb), bf)) > 0) all.append(cb, cn);
      fclose(bf);
      int wl = MultiByteToWideChar(CP_UTF8, 0, all.data(), (int)all.size(), nullptr, 0);
      std::wstring bw(wl, 0);
      if (wl > 0) MultiByteToWideChar(CP_UTF8, 0, all.data(), (int)all.size(), &bw[0], wl);
      size_t pos = 0;
      while (pos < bw.size()) {
        size_t eol = bw.find(L'\n', pos);
        if (eol == std::wstring::npos) eol = bw.size();
        std::wstring line = bw.substr(pos, eol - pos);
        pos = eol + 1;
        if (line.empty() || line[0] == L'#') continue;
        size_t t1 = line.find(L'\t');
        if (t1 == std::wstring::npos || t1 == 0) continue;
        size_t t2 = line.find(L'\t', t1 + 1);
        std::wstring ch = line.substr(0, t1);
        std::wstring syl = line.substr(t1 + 1, t2 == std::wstring::npos ? std::wstring::npos
                                                                       : t2 - t1 - 1);
        if (ch.empty() || syl.empty()) continue;
        const uint16_t sid = sh->dict.SyllableId(syl);
        if (sid != 0) sh->badPinyin[ch[0]].push_back(sid);
      }
    }
  }

  // 自动学到的词 data/userwords.txt（格式同上）：引擎在用户采纳"拼出来的新词"时写入，
  // 所以补词表会随着使用自己长大，不用手工维护。extra.txt 保持"手工维护"的定位。
  sh->userWordsPath = (UserDataDir().empty() ? dataDir : UserDataDir()) + L"\\userwords.txt";
  sh->learnedWords.clear();
  LoadWordList(sh->userWordsPath, &sh->dict, &sh->learnedWords);
  sh->dict.FinishIndex();
  sh->charFreqCh.clear();
  for (const auto& kv : sh->charFreq) {
    if (kv.first.size() == 1) sh->charFreqCh[kv.first[0]] = kv.second;
  }
  Engine conv;
  conv.sh = sh;
  for (uint32_t i = 0; i < sh->dict.WordCount(); ++i) {
    const DictWord& w = sh->dict.Word(i);
    const std::wstring simp = conv.ToSimp(w.text);
    uint32_t mn = w.text.empty() ? 0 : (uint32_t)-1;
    for (wchar_t c : w.text) {
      auto it = sh->charFreqCh.find(c);
      const uint32_t v = (it == sh->charFreqCh.end()) ? 0 : it->second;
      if (v < mn) mn = v;
    }
    sh->dict.SetWordCache(i, simp, mn);
  }
  return true;
}

void Engine::Reset() {
  raw.clear();
  cursor = 0;
  composing = false;
  cur.clear();
  all.clear();
  page = 0;
  selCand = 0;
}

void Engine::TypeString(const char* keys) {
  for (const char* p = keys; *p; ++p) {
    SHORT vs = VkKeyScanW((wchar_t)*p); // 字符 → 虚键
    if (vs == -1) continue;
    NysrfKeyReq req{};
    req.vkey = (UINT)(vs & 0xFF);
    req.down = 1;
    NysrfResp resp;
    OnKey(req, &resp);
  }
}

void Engine::Snapshot(NysrfResp* out) {
  ZeroMemory(out, sizeof(*out));
  out->english = english;
  if (!composing) return;
  out->composing = TRUE;
  out->eat = TRUE;
  Build(out);
}

std::wstring Engine::ToSimp(const std::wstring& s) const {
  if (!sh || s.empty() || (sh->t2s.empty() && sh->t2sPhrases.empty())) return s;
  std::wstring o;
  o.reserve(s.size());
  size_t i = 0;
  while (i < s.size()) {
    size_t hitLen = 0;
    std::wstring hit;
    const size_t room = s.size() - i;
    const size_t maxL = sh->t2sMaxLen < room ? sh->t2sMaxLen : room;
    for (size_t L = maxL; L >= 2; --L) {
      auto it = sh->t2sPhrases.find(s.substr(i, L));
      if (it != sh->t2sPhrases.end()) {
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
    auto it = sh->t2s.find(s[i]);
    o.push_back(it == sh->t2s.end() ? s[i] : it->second);
    ++i;
  }
  return o;
}

void Engine::OnKey(const NysrfKeyReq& k, NysrfResp* out) {
  ZeroMemory(out, sizeof(*out));
  out->english = english;
  // 定时器挂起的「组合中 Shift 独击 -> 当前拼音转英文上屏」：
  // 在下一次按键（down）的回复里先把它作为 passThrough+commit 带出去，
  // DLL 会先把 raw 英文写进文档、再把当前键交还应用（本键不处理）。
  // 只对 down 请求消费；抬起请求不能吃掉它，否则上屏就丢了。
  if (k.down != 0 && pendingShiftEnglish) {
    pendingShiftEnglish = false;
    std::wstring t = pendingShiftText;
    pendingShiftText.clear();
    out->eat = FALSE;
    out->passThrough = TRUE;
    if (!t.empty()) SetCommit(out, t, sh);   // commit=t; composing=FALSE
    out->english = english;
    return;
  }
  if (!k.down) {
    // 按键抬起：只为 Shift 独击切中/英服务，不改动组合，但**必须如实带上当前组合状态**。
    // 否则（ZeroMemory 之后直接 return）回复里 composing=0，谁照它更新界面就会把
    // 候选窗收起来 —— "每按一个字母闪一下"正是这么来的。
    out->composing = composing ? TRUE : FALSE;
  }
  UINT vk = k.vkey;

  // Caps Lock 开启（req.down bit1）：字母键直接上屏大写，不进入拼音组合。
  // 开启大写锁定后只能输出大写 —— 这是用户明确要求的。
  // Caps 位由 TIP 送入（req.down bit1）。注意不能用 GetAsyncKeyState 兜底 ——
  // 它的低位不可靠（实测恒为 0），Windows 文档也明确说不保证。
  if ((k.down & 2) && vk >= 'A' && vk <= 'Z' && !k.ctrl && !k.alt) {
    Reset();
    out->eat = TRUE;
    out->composing = FALSE;
    out->english = english;
    // Windows 惯例：Caps Lock 开 + Shift = 小写（两个修饰键相互抵消）
    out->commit[0] = k.shift ? (wchar_t)(L'a' + (vk - 'A')) : (wchar_t)vk;
    out->commit[1] = 0;
    return;
  }

  if (vk == VK_SHIFT) {
    if (k.down) {
      // 只记按下时刻，不立即切：Shift+A 这类组合的 down 也长这样，得等后续信号区分。
      // Chromium 类应用（Edge/WebView2/ZCode）的抬起根本不会来，按下路径由
      // NysrfShiftTimerTick() 在 300ms 后兜底切（见 pipe_server.cpp）。
      if (sh) {
        sh->shiftPendingAt = GetTickCount();
        sh->shiftPendingSession = this;
      }
      out->eat = FALSE;
      // 关键：Shift 不改组合，回复里**必须带上当前组合状态**。
      // 原来这里直接 return，out 被 ZeroMemory 过、comp 是空的，DLL 收到 comp="" 就把
      // 组合结束了 —— 控制台/只提交通道下等于把正在编辑的拼音字母当英文上屏
      //（用户反馈的"中文编辑中按 Shift 直接转换为英文"）。
      Build(out);
      return;
    }
    // 抬起路径（记事本类应用只送抬起）：500ms 内有过 Shift 组合键就不切；
    // 定时器刚兜底切过（长按后姗姗来迟的抬起）也不重复切。
    const DWORD now = GetTickCount();
    const bool combo = lastShiftedKeyTick != 0 && (now - lastShiftedKeyTick) <= 500;
    const bool autoToggled = lastAutoToggleTick != 0 && (now - lastAutoToggleTick) <= 600;
    // "Shift + 鼠标选择"不是独击：按住 Shift 点选/框选文件、Shift+滚轮时
    // 没有任何字母按键，光看键盘会把它当成单击 Shift 而误切英文。
    // 判据：Shift 抬起前 500ms 内出现过鼠标按键/滚轮。真正的独击前面不会有鼠标动作。
    const bool mouseUsed = sh && sh->lastMouseTick != 0 && (now - sh->lastMouseTick) <= 500;
    // 长按 Shift（>800ms）也按选择/大写处理，不当独击。
    const bool longHold = sh && sh->shiftPendingAt != 0 && (now - sh->shiftPendingAt) > 800;
    const bool tap = !combo && !autoToggled && !mouseUsed && !longHold;
    if (tap) {
      if (composing) {
        // 【组合中 Shift 独击 = 当前拼音直接变英文并切英文】用户要求，参照搜狗：
        // 中文拼音还挂在组合里时按一下 Shift（不是 Shift+字母/长按/鼠标选择），
        // 把已经输入的 raw 字母原样当英文上屏，同时切到英文模式。
        // 以前这里被 `!composing` 挡住（当时是为了修“按 Shift 把组合弄丢”）；
        // 现在改成明确地提交 raw 并给 out->commit，DLL 在 OnTestKeyUp 里上屏。
        std::wstring t = raw;
        Reset();
        english = !english;
        out->english = english;
        if (!t.empty()) {
          SetCommit(out, t, sh);   // out->commit=t, composing=FALSE
          out->english = english;
        }
        lastShiftedKeyTick = 0;
        if (sh) {
          sh->shiftPendingAt = 0;
          sh->shiftPendingSession = nullptr;
        }
        out->eat = FALSE;
        return;
      }
      english = !english;
      out->english = english;
    }
    lastShiftedKeyTick = 0;
    if (sh) {
      sh->shiftPendingAt = 0;
      sh->shiftPendingSession = nullptr;
    }
    out->eat = FALSE;
    // 同上：抬起路径也不能让回复丢掉组合，否则组合会被 DLL 结束掉。
    Build(out);
    return;
  }
  if (k.down) {
    if (k.shift) {
      // Shift 组合键（Shift+A / Shift+Home…）：刷新组合时钟，并取消待决的独击。
      lastShiftedKeyTick = GetTickCount();
      if (sh && sh->shiftPendingSession == this) {
        sh->shiftPendingAt = 0;
        sh->shiftPendingSession = nullptr;
      }
    } else if (sh && sh->shiftPendingSession == this) {
      // Shift 按下后（定时器 300ms 还没到）来了一个不带 Shift 的键：Shift 必然已松开
      // 且不是组合 —— 这就是独击。先切模式，让本键直接落进新模式（英文模式敲字母
      // 才不会先出一个中文候选再翻转）。
      const DWORD age = GetTickCount() - sh->shiftPendingAt;
      if (!composing && age <= 600) {
        english = !english;
        out->english = english;
      }
      sh->shiftPendingAt = 0;
      sh->shiftPendingSession = nullptr;
    }
  }

  if (k.down && (k.ctrl || k.alt)) {
    if (composing) Reset();
    out->eat = FALSE;
    return;
  }

  // ---- v 模式（按键层）----
  // 放在中英分支之前，两种模式都覆盖。Build() 只在字母键时调用，
  // 数字/运算符走不到那里，所以必须在这里接住。
  if (k.down && composing && !raw.empty() &&
      (raw[0] == L'v' || raw[0] == L'V')) {
    const bool isDigit = (vk >= '0' && vk <= '9');
    bool isOp = false;
    wchar_t op = 0;
    switch (vk) {
      case VK_ADD:      op = L'+'; isOp = true; break;
      case VK_SUBTRACT: op = L'-'; isOp = true; break;
      case VK_MULTIPLY: op = L'*'; isOp = true; break;
      case VK_DIVIDE:   op = L'/'; isOp = true; break;
      case VK_OEM_PLUS: op = L'+'; isOp = true; break;
      case VK_OEM_MINUS: op = L'-'; isOp = true; break;
      case VK_OEM_5:    op = L'*'; isOp = true; break;
      case VK_OEM_2:    op = L'/'; isOp = true; break;
      case VK_OEM_3:    op = L'^'; isOp = true; break;
      case VK_OEM_4:    op = L'('; isOp = true; break;
      case VK_OEM_6:    op = L')'; isOp = true; break;
      default: break;
    }
    if (isDigit || isOp) {
      raw.push_back(isDigit ? (wchar_t)vk : op);
      cursor = raw.size();
      page = 0;
      selCand = 0;
      Build(out);
      out->eat = TRUE;
      return;
    }
  }

  // 【未组合时的功能键一律直通】用户反馈：在网页登录框里没敲字按 Enter 不提交，
  // 因为引擎把 Enter 吞了。这里显式放行 —— 只要没在组合（raw 为空且 composing=false），
  // Enter / Space / Tab / Esc 都原样交给应用，输入法完全不参与。
  if (k.down && !composing && raw.empty() &&
      (vk == VK_RETURN || vk == VK_SPACE || vk == VK_TAB || vk == VK_ESCAPE)) {
    out->eat = FALSE;
    return;
  }

  if (english) {
    // ---- 英文模式：字母进"联想组合"，候选窗给英文词 ----
    // 托盘菜单可以把英文联想关掉（sh->enSuggest）：关掉就恢复成"一律直通"的旧行为。
    if (!sh || !sh->enSuggest) {
      out->eat = FALSE;
      return;
    }
    // 设计取舍：DLL 侧只有"吞键"才会 ApplyReply，所以"结束联想 + 该键仍要正常输入"
    // 靠 resp.passThrough（先提交、再把键放给应用）实现。
    const bool down = k.down != 0;
    // 提交时按输入的"大小写风格"还原：首字母大写跟 raw[0]；整串都大写则整词大写。
    auto EnCase = [&](std::wstring t) {
      if (raw.empty() || t.empty()) return t;
      if (raw[0] >= L'A' && raw[0] <= L'Z' && t[0] >= L'a' && t[0] <= L'z')
        t[0] = (wchar_t)(t[0] - 32); // 只在目标是小写字母时抬升。
                                     // 原来无条件减 32：原样串本身已是大写时，
                                     // 'C'-32='#'、'H'-32='(' —— 用户反馈的乱码就是这个。
      if (raw.size() > 1) {
        bool allUpper = true;
        for (wchar_t c : raw)
          if (c >= L'a' && c <= L'z') { allUpper = false; break; }
        if (allUpper)
          for (auto& c : t)
            if (c >= L'a' && c <= L'z') c = (wchar_t)(c - 32);
      }
      return t;
    };
    if (vk >= 'A' && vk <= 'Z') {
      if (!down) {
        out->eat = TRUE; // 组合中吞掉 keyup
        return;
      }
      // Shift 时存大写：提交候选时据 raw[0] 复原首字母大小写（Hello / hello）
      const wchar_t ch = k.shift ? (wchar_t)vk : (wchar_t)(L'a' + (vk - 'A'));
      // v 起手：在英文模式里也要先接管，否则 v 单独一次就会被当成英文提交掉，
      // 后面按数字就拼不成 v1（用户实测 v1 出不来）。
      if (!composing && ch == L'v') {
        raw.assign(1, ch);
        composing = true;
        cursor = 1;
        page = 0;
        selCand = 0;
        out->composing = 1;
        out->eat = TRUE;
        return;
      }
      if (composing) {
        raw.push_back(ch);
      } else {
        raw.assign(1, ch);
        composing = true;
      }
      cursor = raw.size();
      page = 0;
      selCand = 0;
      Build(out);
      out->eat = TRUE;
      return;
    }
    if (!composing) { // 没在联想组合中：保持原样全直通（旧行为）
      out->eat = FALSE;
      return;
    }
    if (!down) {
      out->eat = TRUE;
      return;
    }
    if (vk == VK_BACK) {
      if (!raw.empty()) raw.pop_back();
      cursor = raw.size();
      if (raw.empty()) {
        Reset();
        out->eat = TRUE;
        return;
      }
      page = 0;
      selCand = 0;
      Build(out);
      out->eat = TRUE;
      return;
    }
    // 【带 Shift 时不当选词键】中文模式下 Shift+1..0 要出 ！＠＃＄％＾＆＊（），
    // 但这里原来无条件把 1-9 当"选第 N 个候选"，直接把 Shift+数字 吃掉了，
    // 所以 Shift+数字 永远打不出中文符号（2026-11-28 用户实测）。
    if (!k.shift && vk >= '1' && vk <= '9') {
      const int i = vk - '1';
      if (i < (int)cur.size()) {
        SetCommit(out, EnCase(cur[i].text), sh); // 全角模式连英文提交也全角化
        Reset();
        out->eat = TRUE;
      } else {
        out->eat = FALSE;
      }
      return;
    }
    if (vk == VK_SPACE || vk == VK_RETURN || vk == VK_ESCAPE) {
      // 空格 = 采纳选中的候选；回车 / Esc = 按原样上屏（不丢已敲的字母）
      std::wstring t;
      if (vk == VK_SPACE && !cur.empty()) {
        const int i = (selCand >= 0 && selCand < (int)cur.size()) ? selCand : 0;
        t = EnCase(cur[i].text);
      } else {
        t = raw;
      }
      SetCommit(out, t, sh);
      Reset();
      out->eat = TRUE;
      return;
    }
    // 其余键（标点 / 方向键 / Tab / F 键…）：结束联想并把已输入的字母提交掉，
    // 同时把这个键原样放给应用 —— 顺序正确：用户看到的正是"先出字母，再出该键的效果"。
    SetCommit(out, raw, sh);
    Reset();
    out->eat = FALSE;
    out->passThrough = TRUE;
    return;
  }

  bool letter = (vk >= 'A' && vk <= 'Z');

  if (letter) {
    if (!k.down) { out->eat = FALSE; return; }
    if (cursor > raw.size()) cursor = raw.size();
    raw.insert(cursor, 1, (wchar_t)(L'a' + (vk - 'A'))); // 插在光标处，不是永远追加
    cursor++;
    page = 0; // 词串变了：回第一页，选中项也回到第一个
    selCand = 0;
    composing = true;
    Build(out);
    out->eat = TRUE;
    return;
  }

  if (!composing) {
    // 中文模式下即使没在组合，也要直接出全角标点（这是"打不出中文标点"的根因）。
    // 不转换的键照常直通给应用。keyup 一起吞掉，免得应用再收到这个键。
    if (vk == VK_OEM_7) {
      // 成对引号：交替出 “ ” （Shift）与 ‘ ’ 。
      // quoteOpen 故意不随 Reset() 清空 —— Reset 每次上屏都会调，清了就永远只有左引号。
      if (k.down) {
        wchar_t q;
        if (k.shift) {
          q = (quoteOpen & 2) ? L'”' : L'“';
          quoteOpen ^= 2;
        } else {
          q = (quoteOpen & 1) ? L'’' : L'‘';
          quoteOpen ^= 1;
        }
            SetCommit(out, std::wstring(1, q), nullptr);
      }
      out->eat = TRUE;
      return;
    }
    const wchar_t* p = ChinesePunct(vk, k.shift != 0);
    if (p) {
          if (k.down) SetCommit(out, p, nullptr);
      out->eat = TRUE;
      return;
    }
    out->eat = FALSE;
    return;
  }

  if (!k.down) { out->eat = TRUE; return; } // 组合中吞掉所有 keyup

  // 上屏"选中的那个"：空格 / 回车 / 中文标点都走这里。
  // 选中项由 ↑/↓ 移动，默认仍是第一个 —— 不动选择时行为与以前完全一致。
  // 【部分上屏】尝试只上屏"候选覆盖的那部分音节"，剩余拼音留在组合里。
  // 返回 true 表示已按部分上屏处理（调用方不要再 Reset）。
  // 判据：候选文本字数 C 与组合音节数 S 比较；C < S 才拆。
  auto TryPartialCommit = [&](const std::wstring& text, NysrfResp* o) -> bool {
    if (text.empty() || raw.empty()) return false;
    std::vector<uint16_t> seq;
    std::string tail;
    Segment(raw, seq, tail);
    const size_t S = seq.size();
    const size_t C = text.size();
    if (S < 2 || C == 0 || C >= S) return false;   // 覆盖全部音节 -> 走整串上屏

    // 前 C 个音节占用的**字母数**（含可能存在的撇号）
    size_t letters = 0;
    for (size_t k = 0; k < C; ++k) {
      const std::wstring syl = sh->dict.SyllableText(seq[k]);
      letters += syl.size();
    }
    // raw 里可能夹着撇号（xi'an），按顺序数出前 letters 个字母真实占的字符数
    size_t consumed = 0, got = 0;
    while (consumed < raw.size() && got < letters) {
      if (raw[consumed] != L'\'') ++got;
      ++consumed;
    }
    if (consumed == 0 || consumed >= raw.size()) return false;

    // 累积（供组合结束时学词组）
    if (m_partialPinyin.empty()) m_partialPinyin = raw;
    m_partialText += text;

    // 这里**不能**调 Learn(text)：此刻 raw 还是整串，会把「无」按 wu li qu niao
    // 记进自动词表。分段上屏的 boost 由 FinishPartial 统一处理。
    SetCommit(o, text, sh);            // 这一段上屏（中文出口：繁简/全角生效）
    raw = raw.substr(consumed);        // 剩余拼音继续留着
    cursor = raw.size();
    page = 0;
    selCand = 0;
    Build(o);                          // 用剩余拼音重建候选
    o->eat = TRUE;
    return true;
  };

  // 组合彻底结束时调用：如果这次是分段拼出来的词组，学进自动词表。
  auto FinishPartial = [&]() {
    if (m_partialPinyin.empty() || m_partialText.size() < 2) {
      m_partialText.clear();
      m_partialPinyin.clear();
      return;
    }
    // 【合理性校验】拒绝同一个字反复出现的垃圾词组。
    // 曾经的 bug：m_partialPinyin 一旦设置就一直存在，用户连续选字时
    // m_partialText 无限累加，学出了「理理理理理理」这种候选（用户实测）。
    // 判定：任一字符出现次数 > 总长的一半，就认为是垃圾累积，直接丢弃。
    {
      bool junk = false;
      for (size_t i2 = 0; i2 < m_partialText.size() && !junk; ++i2) {
        size_t cnt = 0;
        for (size_t j2 = 0; j2 < m_partialText.size(); ++j2)
          if (m_partialText[j2] == m_partialText[i2]) ++cnt;
        if (cnt * 2 > m_partialText.size()) junk = true;
      }
      if (junk) {
        m_partialText.clear();
        m_partialPinyin.clear();
        return;
      }
    }
    const std::wstring text = m_partialText;
    const std::wstring py = m_partialPinyin;
    m_partialText.clear();
    m_partialPinyin.clear();
    // 已经学过就跳过
    for (auto& kv : sh->learnedWords)
      if (kv.first == text) return;
    if (sh->learnedWords.size() >= 5000) return;
    std::vector<uint16_t> seq;
    std::string tail;
    Segment(py, seq, tail);
    if (seq.size() < 2) return;
    sh->boost[text] += 2;   // 分段拼过就说明用户认这个词组，额外加权
    if (!sh->dict.AddWord(text, seq, 30000 + (uint32_t)sh->boost[text] * 1000)) return;
    {
      const uint32_t ni = sh->dict.WordCount() - 1;
      if (sh->dict.Word(ni).text == text) {
        uint32_t mn = text.empty() ? 0 : (uint32_t)-1;
        for (wchar_t c : text) {
          auto it = sh->charFreqCh.find(c);
          const uint32_t v = (it == sh->charFreqCh.end()) ? 0 : it->second;
          if (v < mn) mn = v;
        }
        sh->dict.SetWordCache(ni, ToSimp(text), mn);
      }
    }
    std::wstring pyOut;
    for (uint16_t id : seq) {
      if (!pyOut.empty()) pyOut += L' ';
      pyOut += sh->dict.SyllableText(id);
    }
    sh->learnedWords.emplace_back(text, pyOut);
    EngineScheduleUserPersist(sh, NYSRF_PERSIST_WORDS | NYSRF_PERSIST_DICT);
  };

  auto CommitSelected = [&](const wchar_t* punct) {
    const int i = (selCand >= 0 && selCand < (int)cur.size()) ? selCand : 0;
    // 【部分上屏】候选只覆盖前几个音节时，只上屏那部分，剩余拼音继续组合。
    // 这样敲 wuliquniao 后可以先选「无」，再接着选「理」「取闹」。
    if (!punct && !cur.empty() && TryPartialCommit(cur[i].text, out)) return;
    std::wstring t = cur.empty() ? raw : cur[i].text;
    if (!cur.empty()) Learn(cur[i].text);
    if (punct) t += punct;
    // 走到这里说明这一段覆盖了剩余全部音节 —— 它同样是词组的一部分，
    // 必须先并入累积再 FinishPartial，否则「无理取闹」只会记成「无理」。
    if (!m_partialPinyin.empty()) m_partialText += (cur.empty() ? raw : cur[i].text);
    SetCommit(out, t, sh); // 中文出口：繁体/全角在这里生效（Learn 已按简体记过）
    FinishPartial();       // 分段拼出来的词组在这里落盘
    Reset(); // Reset 会清空 cur/raw，所以 t 与 Learn 必须先算完
    out->eat = TRUE;
  };

  switch (vk) {
    case VK_ESCAPE:
      Reset();
      out->eat = TRUE;
      return;
    case VK_BACK: {
      if (cursor > raw.size()) cursor = raw.size();
      if (cursor > 0) { raw.erase(cursor - 1, 1); cursor--; } // 删光标前一个字
      page = 0; // 退格后候选集变了：回第一页、选中项回第一个
      selCand = 0;
      if (raw.empty()) {
        Reset();
        out->eat = TRUE;
        return;
      }
      Build(out);
      out->eat = TRUE;
      return;
    }
    case VK_DELETE: {
      if (cursor < raw.size()) raw.erase(cursor, 1); // 删光标后一个字
      page = 0;
      selCand = 0;
      if (raw.empty()) {
        Reset();
        out->eat = TRUE;
        return;
      }
      Build(out);
      out->eat = TRUE;
      return;
    }
    case VK_SPACE: {
      CommitSelected(0); // 空格 = 确认选中项
      return;
    }
    case VK_RETURN: {
      if (k.shift) {
        // Shift+回车：保留"原样上屏字母"这条退路（原来回车的语义）
        SetCommit(out, raw, sh);
        Reset();
        out->eat = TRUE;
      } else {
        CommitSelected(0); // 回车 = 确认选中项（与空格一致）
      }
      return;
    }
    default: break;
  }

  // 移动候选选中项；走到本页尽头自动翻页（这才是搜狗方向键的手感）。
  // 竖排的 ↑/↓ 和横排的 ←/→ 共用这一份逻辑。
  auto MoveSel = [&](bool fwd) {
    if (fwd) {
      if (selCand + 1 < (int)cur.size()) {
        selCand++;
      } else if (page + 1 < PageCount()) {
        page++;   // 本页到底 -> 下一页第一个
        selCand = 0;
      }
    } else {
      if (selCand > 0) {
        selCand--;
      } else if (page > 0) {
        page--;   // 本页到头 -> 上一页最后一个（SlicePage 会把 selCand 夹到末项）
        selCand = 1000000;
      }
    }
    Build(out);
    out->eat = TRUE;
  };

  // ←/→ 翻页（用户要求）。原来只在横排下移动选中项、竖排下移动拼音光标，
  // 现在**两种布局都直接翻页**：← 上一页、→ 下一页，翻完回到该页页首。
  // 拼音串内的跳转交给 Home/End（见下面那段），选中项移动用 ↑/↓。
  if (vk == VK_LEFT || vk == VK_RIGHT) {
    const int lastPage = PageCount() - 1;
    int np = page + (vk == VK_RIGHT ? 1 : -1);
    if (np < 0) np = 0;
    if (np > lastPage) np = lastPage;
    page = np;
    selCand = 0; // 翻页回到页首第一个
    Build(out);
    out->eat = TRUE;
    return;
  }

  // ↑/↓ 移动选中项：横排竖排统一（走到本页尽头自动跨页，保持原来手感）。
  if (vk == VK_UP || vk == VK_DOWN) {
    MoveSel(vk == VK_DOWN);
    return;
  }

  // 光标移动（搜狗习惯）：←/→ 在拼音串里移一格，Home/End 到串首/串尾。
  // 移完 Build 会重算高亮段；之后的输入也插到光标处。
  // 注意：←/→ 已在上面被翻页分支 return 掉了，这里只剩 Home/End。
  // 原来写成 vk == VK_LEFT || vk == VK_RIGHT || ... 是死代码，容易误导。
  if (vk == VK_HOME || vk == VK_END) {
    if (cursor > raw.size()) cursor = raw.size();
    if (vk == VK_LEFT) {
      if (cursor > 0) cursor--;
    } else if (vk == VK_RIGHT) {
      if (cursor < raw.size()) cursor++;
    } else if (vk == VK_HOME) {
      cursor = 0;
    } else {
      cursor = raw.size();
    }
    Build(out);
    out->eat = TRUE; // 组合中吞掉，别让应用去移它自己的光标
    return;
  }

  // ↑/↓：上下移动候选选择（与布局无关，竖排横排都一样）
  if (vk == VK_UP || vk == VK_DOWN) {
    MoveSel(vk == VK_DOWN);
    return;
  }

  // 显式翻页：`-` / PageUp 上一页，`=` / PageDown 下一页。
  // （`,` `.` `;` `/` 已被"上屏首选 + 中文标点"占用，不能拿来翻页）
  if (vk == VK_OEM_MINUS || vk == VK_PRIOR || vk == VK_OEM_PLUS || vk == VK_NEXT) {
    const bool fwd = (vk == VK_OEM_PLUS || vk == VK_NEXT);
    int np = page + (fwd ? 1 : -1);
    if (np < 0) np = 0;
    const int last = PageCount() - 1;
    if (np > last) np = last;
    page = np;
    selCand = 0;     // 显式翻页回到页首第一个
    Build(out);      // 重新填组合串/候选/页码
    out->eat = TRUE; // 组合中一律吞掉，别让应用收到 PageUp/PageDown
    return;
  }

  // 组合中 1-9 = 选第 N 个候选；但带 Shift 时要出 ！＠＃ 等中文符号，不能当选词键
  if (!k.shift && vk >= '1' && vk <= '9') {
    int i = vk - '1';
    if (i < (int)cur.size()) {
      // 【部分上屏】优先尝试只上屏候选覆盖的音节，剩余拼音续组合
      if (TryPartialCommit(cur[i].text, out)) return;
      Learn(cur[i].text);
      if (!m_partialPinyin.empty()) m_partialText += cur[i].text;  // 最后一段也算词组的一部分
      SetCommit(out, cur[i].text, sh); // 中文出口：繁体/全角在这里生效
      FinishPartial();
      Reset();
      out->eat = TRUE;
    } else {
      out->eat = FALSE;
    }
    return;
  }

  // 注意排除 `'`：组合中它必须是音节分隔符（xi'an），不能当全角标点。
  const wchar_t* punct = (vk == VK_OEM_7) ? nullptr : ChinesePunct(vk, k.shift != 0);
  if (punct) {
    CommitSelected(punct); // 上屏选中项 + 全角标点
    return;
  }

  if (vk == VK_OEM_7) { // 撇号：音节分隔
    if (cursor > raw.size()) cursor = raw.size();
    raw.insert(cursor, 1, L'\'');
    cursor++;
    page = 0;
    selCand = 0;
    Build(out);
    out->eat = TRUE;
    return;
  }

  out->eat = FALSE; // 其余直通
}
