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

static void WriteUserDictFile(const std::wstring& path,
                              const std::unordered_map<std::wstring, uint32_t>& boostSyl) {
  if (path.empty()) return;
  FILE* f = _wfopen(path.c_str(), L"wb");
  if (!f) return;
  std::string out;
  char tmp[512];
  // 【新格式：词\t音节key\t次数】按音节记录，这样「时候」的选择只作用于 shihou。
  // 旧的 2 列格式（词\t次数）会退化成整词 boost，导致 shifou 也被「时候」顶掉。
  for (auto& kv : boostSyl) {
    // key 形如 "401,119@时候"，拆成 (音节key, 词)
    const size_t at = kv.first.find(L'@');
    if (at == std::wstring::npos || at == 0) continue;
    const std::wstring syl = kv.first.substr(0, at);
    const std::wstring word = kv.first.substr(at + 1);
    int n = WideCharToMultiByte(CP_UTF8, 0, word.c_str(), -1, tmp, sizeof(tmp), nullptr, nullptr);
    if (n <= 0) continue;
    out.append(tmp, n - 1);
    out += "\t";
    int m = WideCharToMultiByte(CP_UTF8, 0, syl.c_str(), -1, tmp, sizeof(tmp), nullptr, nullptr);
    if (m > 0) out.append(tmp, m - 1);
    out += "\t" + std::to_string(kv.second) + "\n";
  }
  fwrite(out.data(), 1, out.size(), f);
  fclose(f);
}

void Engine::SaveUserDict() {
  if (!sh || sh->userDictPath.empty()) return;
  WriteUserDictFile(sh->userDictPath, sh->boostSyl);
}

namespace {
void (*g_persistLock)() = nullptr;
void (*g_persistUnlock)() = nullptr;
EngineShared* g_persistSh = nullptr;
#ifdef _WIN32
HANDLE g_persistEvent = nullptr;
HANDLE g_persistThread = nullptr;
std::atomic<bool> g_persistStop{false};
std::atomic<bool> g_persistRunning{false};

void PersistLock() {
  if (g_persistLock) g_persistLock();
}
void PersistUnlock() {
  if (g_persistUnlock) g_persistUnlock();
}

void WritePersistSnapshot(EngineShared* sh, unsigned flags,
                          const std::unordered_map<std::wstring, uint32_t>& boostSyl,
                          const std::unordered_map<std::wstring, std::unordered_map<std::wstring, uint32_t>>& pairs,
                          const std::vector<std::pair<std::wstring, std::wstring>>& learned,
                          const std::unordered_map<std::wstring, uint32_t>& boost) {
  if (!sh) return;
  if ((flags & NYSRF_PERSIST_DICT) && !sh->userDictPath.empty())
    WriteUserDictFile(sh->userDictPath, boostSyl);
  if ((flags & NYSRF_PERSIST_BIGRAM) && !sh->userBigramPath.empty())
    Bigram::SaveUserOverlay(sh->userBigramPath, pairs);
  if ((flags & NYSRF_PERSIST_WORDS) && !sh->userWordsPath.empty()) {
    FILE* f = _wfopen(sh->userWordsPath.c_str(), L"wb");
    if (f) {
      std::string out;
      for (auto& kv : learned) {
        char tmp[256];
        int n = WideCharToMultiByte(CP_UTF8, 0, kv.first.c_str(), -1, tmp, sizeof(tmp), nullptr, nullptr);
        if (n <= 0) continue;
        out.append(tmp, n - 1);
        out += '\t';
        n = WideCharToMultiByte(CP_UTF8, 0, kv.second.c_str(), -1, tmp, sizeof(tmp), nullptr, nullptr);
        if (n > 0) out.append(tmp, n - 1);
        uint32_t cnt = 1;
        auto it = boost.find(kv.first);
        if (it != boost.end()) cnt = it->second;
        out += '\t' + std::to_string(cnt) + "\n";
      }
      const char* hdr =
          "# nysrf 自动学到的词（引擎按使用记录写入，手工编辑也可以，格式同 extra.txt）\n"
          "# 词<TAB>拼音(空格分隔)<TAB>次数\n";
      fwrite(hdr, 1, strlen(hdr), f);
      fwrite(out.data(), 1, out.size(), f);
      fclose(f);
    }
  }
}

bool SnapshotAndClear(EngineShared* sh, unsigned* flags,
                      std::unordered_map<std::wstring, uint32_t>* boostSyl,
                      std::unordered_map<std::wstring, std::unordered_map<std::wstring, uint32_t>>* pairs,
                      std::vector<std::pair<std::wstring, std::wstring>>* learned,
                      std::unordered_map<std::wstring, uint32_t>* boost) {
  PersistLock();
  const unsigned dirty = sh ? (unsigned)sh->persistDirty : 0;
  if (!sh || dirty == 0) {
    PersistUnlock();
    return false;
  }
  *flags = dirty;
  sh->persistDirty = 0;
  if (dirty & NYSRF_PERSIST_DICT) *boostSyl = sh->boostSyl;
  if (dirty & NYSRF_PERSIST_BIGRAM) sh->bigram.CopyUserOverlay(pairs, nullptr);
  if (dirty & NYSRF_PERSIST_WORDS) {
    *learned = sh->learnedWords;
    *boost = sh->boost;
  }
  PersistUnlock();
  return true;
}

DWORD WINAPI PersistThread(LPVOID) {
  while (!g_persistStop.load(std::memory_order_relaxed)) {
    WaitForSingleObject(g_persistEvent, 400);
    EngineShared* sh = g_persistSh;
    if (!sh) continue;
    unsigned flags = 0;
    std::unordered_map<std::wstring, uint32_t> boostSyl, boost;
    std::unordered_map<std::wstring, std::unordered_map<std::wstring, uint32_t>> pairs;
    std::vector<std::pair<std::wstring, std::wstring>> learned;
    if (!SnapshotAndClear(sh, &flags, &boostSyl, &pairs, &learned, &boost)) continue;
    WritePersistSnapshot(sh, flags, boostSyl, pairs, learned, boost);
  }
  return 0;
}
#endif
}  // namespace

void EngineSetPersistLock(void (*lock)(), void (*unlock)()) {
  g_persistLock = lock;
  g_persistUnlock = unlock;
}

void EngineScheduleUserPersist(EngineShared* sh, unsigned flags) {
  if (!sh || flags == 0) return;
#ifdef _WIN32
  if (g_persistRunning.load(std::memory_order_relaxed)) {
    PersistLock();
    sh->persistDirty |= flags;
    PersistUnlock();
    if (g_persistEvent) SetEvent(g_persistEvent);
    return;
  }
#endif
  sh->persistDirty |= flags;
  EngineFlushUserData(sh);
}

void EngineFlushUserData(EngineShared* sh) {
  if (!sh) return;
#ifdef _WIN32
  PersistLock();
#endif
  const unsigned flags = (unsigned)sh->persistDirty;
  sh->persistDirty = 0;
  std::unordered_map<std::wstring, uint32_t> boostSyl, boost;
  std::unordered_map<std::wstring, std::unordered_map<std::wstring, uint32_t>> pairs;
  std::vector<std::pair<std::wstring, std::wstring>> learned;
  if (flags & NYSRF_PERSIST_DICT) boostSyl = sh->boostSyl;
  if (flags & NYSRF_PERSIST_BIGRAM) sh->bigram.CopyUserOverlay(&pairs, nullptr);
  if (flags & NYSRF_PERSIST_WORDS) {
    learned = sh->learnedWords;
    boost = sh->boost;
  }
#ifdef _WIN32
  PersistUnlock();
  WritePersistSnapshot(sh, flags, boostSyl, pairs, learned, boost);
#else
  if ((flags & NYSRF_PERSIST_DICT) && !sh->userDictPath.empty())
    WriteUserDictFile(sh->userDictPath, boostSyl);
  if ((flags & NYSRF_PERSIST_BIGRAM) && !sh->userBigramPath.empty())
    Bigram::SaveUserOverlay(sh->userBigramPath, pairs);
  if ((flags & NYSRF_PERSIST_WORDS) && !sh->userWordsPath.empty())
    SaveUserWords(sh);
#endif
}

void EngineStartUserPersist(EngineShared* sh) {
  g_persistSh = sh;
#ifdef _WIN32
  if (g_persistRunning.load(std::memory_order_relaxed)) return;
  g_persistStop.store(false, std::memory_order_relaxed);
  if (!g_persistEvent) g_persistEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
  g_persistThread = CreateThread(nullptr, 0, PersistThread, nullptr, 0, nullptr);
  if (g_persistThread) g_persistRunning.store(true, std::memory_order_relaxed);
#endif
}

void EngineStopUserPersist() {
#ifdef _WIN32
  if (!g_persistRunning.load(std::memory_order_relaxed)) {
    EngineFlushUserData(g_persistSh);
    return;
  }
  g_persistStop.store(true, std::memory_order_relaxed);
  if (g_persistEvent) SetEvent(g_persistEvent);
  if (g_persistThread) {
    WaitForSingleObject(g_persistThread, 2000);
    CloseHandle(g_persistThread);
    g_persistThread = nullptr;
  }
  g_persistRunning.store(false, std::memory_order_relaxed);
#endif
  EngineFlushUserData(g_persistSh);
}

void Engine::Learn(const std::wstring& word) {
  if (word.empty() || !sh) return;
  const std::wstring simp = ToSimp(word);
  sh->boost[simp]++; // 用户词表也存简体，跟候选一致
  // 【按音节记录】同一个词在不同拼音下的选择要分开算：
  // 用户选「时候」是在 shihou 下选的，不该让 shifou 也把「时候」顶到首位。
  if (!sh->m_curSylKey.empty()) sh->boostSyl[sh->m_curSylKey + L"@" + simp]++;
  sh->lastUse[simp] = ++sh->useSeq; // 记下"最近用过"，次数相同时靠它定先后
  // ③ 用户学习回写词级 bigram：把采纳的文本切成相邻词对累进表里，越用越准。
  // 与搜狗"用户选择学习"对齐：用户选中的搭配成为 P(后词|前词) 的数据源。
  if (sh && sh->bigram.loaded()) {
    std::vector<std::wstring> ws = sh->bigram.Cut(simp);
    if (ws.size() >= 2) {
      bool changed = false;
      for (size_t i = 0; i + 1 < ws.size(); ++i) {
        sh->bigram.AddPair(ws[i], ws[i + 1]);
        changed = true;
      }
      if (changed && !sh->userBigramPath.empty())
        EngineScheduleUserPersist(sh, NYSRF_PERSIST_BIGRAM);
    }
  }
  EngineScheduleUserPersist(sh, NYSRF_PERSIST_DICT);
  // 词典里没有、是这次用"词组拼接"拼出来的新词（例如 zuoguo -> 做过）：
  // 记进自动词表并落盘，下次它就是正式候选了。这才是"补词表按使用记录自动增加"。
  // 只认 JoinPhrase 的产物 —— 联想出来的长词音节数和当前输入不一致，
  // 按当前 seq 记会写出错误的拼音。
  // 【通用词组自学习】原来这里只认 JoinPhrase 的产物，导致
  // 「敲 wu 选 无、敲 li 选 理、敲 quniao 选 取闹」之后，
  // 再敲 wuliquniao 出来的「无理取闹」只是 DP 拼的，并不会被记住。
  // 现在：只要本次提交的文本能被当前组合串的拼音完整覆盖，
  //       就把它当成一个词组学进自动词表（对所有词组通用）。
  // 只认 JoinPhrase 产物：raw 兜底会在分段上屏场景把「无」按整串拼音记错，
  // 词组学习统一交给 FinishPartial（它在组合真正结束时用累积文字 + 原始拼音落盘）。
  if (m_joinSeq.empty() || simp != ToSimp(m_joinText)) return;
  std::vector<uint16_t> learnSeq = m_joinSeq;
  for (auto& kv : sh->learnedWords)
    if (kv.first == simp) return; // 已经学过
  if (sh->learnedWords.size() >= 5000) return; // 设个上限，别无限长
  std::wstring py;
  for (uint16_t id : learnSeq) {
    if (!py.empty()) py += L' ';
    py += sh->dict.SyllableText(id);
  }
  const uint32_t freq = 10000 + (uint32_t)sh->boost[simp] * 1000; // 越常用越靠前
  if (sh->dict.AddWord(simp, learnSeq, freq)) {
    sh->learnedWords.emplace_back(simp, py);
    const uint32_t ni = sh->dict.WordCount() - 1;
    if (sh->dict.Word(ni).text == simp) {
      uint32_t mn = simp.empty() ? 0 : (uint32_t)-1;
      for (wchar_t c : simp) {
        auto it = sh->charFreqCh.find(c);
        const uint32_t v = (it == sh->charFreqCh.end()) ? 0 : it->second;
        if (v < mn) mn = v;
      }
      sh->dict.SetWordCache(ni, simp, mn);
    }
    EngineScheduleUserPersist(sh, NYSRF_PERSIST_WORDS);
  }
}
