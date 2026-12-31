#include "server/dict.h"
#include <cstdio>
#include <algorithm>
#include <cstring>

bool Dict::Load(const wchar_t* path) {
  m_loaded = false;
  m_syllables.clear();
  m_sylId.clear();
  m_words.clear();
  m_buckets.clear();
  m_jianpin.clear();
  m_exact.clear();
  m_indexed = false;
  m_freqMass = 1;
  m_sylWeight.clear();
  for (auto& v : m_sylByFirst) v.clear();
  FILE* f = _wfopen(path, L"rb");
  if (!f) return false;
  char magic[4];
  uint32_t sylCount = 0, wordCount = 0, bucketCount = 0;
  if (fread(magic, 1, 4, f) != 4 || memcmp(magic, "NYD1", 4) != 0 ||
      fread(&sylCount, 4, 1, f) != 1 || fread(&wordCount, 4, 1, f) != 1 ||
      fread(&bucketCount, 4, 1, f) != 1) {
    fclose(f);
    return false;
  }
  m_syllables.resize(sylCount);
  for (uint32_t i = 0; i < sylCount; ++i) {
    uint8_t len = 0;
    if (fread(&len, 1, 1, f) != 1 || len > 8) { fclose(f); return false; }
    char buf[8] = {0};
    if (fread(buf, 1, len, f) != len) { fclose(f); return false; }
    m_syllables[i] = std::wstring(buf, buf + len);
    m_sylId[m_syllables[i]] = (uint16_t)i;
  }
  m_words.resize(wordCount);
  for (uint32_t i = 0; i < wordCount; ++i) {
    uint16_t textLen = 0;
    if (fread(&textLen, 2, 1, f) != 1) { fclose(f); return false; }
    m_words[i].text.resize(textLen);
    if (textLen && fread(&m_words[i].text[0], 2, textLen, f) != textLen) { fclose(f); return false; }
    uint8_t sylCount2 = 0;
    if (fread(&sylCount2, 1, 1, f) != 1 || sylCount2 > 16) { fclose(f); return false; }
    m_words[i].syls.resize(sylCount2);
    for (int k = 0; k < sylCount2; ++k) {
      uint16_t id = 0;
      if (fread(&id, 2, 1, f) != 1) { fclose(f); return false; }
      m_words[i].syls[k] = id;
    }
    if (fread(&m_words[i].freq, 4, 1, f) != 1) { fclose(f); return false; }
    // 【词频兜底】dict.bin 里有 41,444 个多字词的 freq 是 **0**（占多字词的 32%），
    // 例如「拉取 la qu」。0 分意味着任何词都能压过它 —— 用户实测打 laqu
    // 首选是「拿去」（引擎拼出来的），而词库里真有「拉取」却排在后面。
    // 这是语料缺失而不是"词很生僻"，所以给一个下限让它能公平参与竞争：
    // 下限 300 远低于真实常用词（几百~几十万），不会把生僻词顶上来。
    if (m_words[i].freq == 0 && m_words[i].text.size() >= 2) m_words[i].freq = 300;
  }
  m_buckets.resize(sylCount);
  for (uint32_t b = 0; b < bucketCount; ++b) {
    uint16_t id = 0;
    uint32_t start = 0, count = 0;
    if (fread(&id, 2, 1, f) != 1 || fread(&start, 4, 1, f) != 1 || fread(&count, 4, 1, f) != 1)
      break; // start 未用，保持兼容
    (void)start;
    if (id >= sylCount) continue;
    m_buckets[id].reserve(count);
  }
  fclose(f);
  // 桶与简拼索引在内存构建（文件里的 start 占位不依赖）
  for (uint32_t i = 0; i < m_words.size(); ++i) {
    if (!m_words[i].syls.empty()) m_buckets[m_words[i].syls[0]].push_back(i);
    std::string ini;
    for (uint16_t s : m_words[i].syls) {
      const std::wstring& t = m_syllables[s];
      if (!t.empty()) ini += (char)(t[0] >= 'A' && t[0] <= 'Z' ? t[0] + 32 : t[0]);
    }
    if (!ini.empty()) m_jianpin[ini].push_back(i);
  }
  FinishIndex();
  m_loaded = true;
  return true;
}

std::string Dict::SeqKey(const std::vector<uint16_t>& seq) {
  return std::string(reinterpret_cast<const char*>(seq.data()), seq.size() * sizeof(uint16_t));
}

void Dict::RebuildExact() {
  m_exact.clear();
  m_exact.reserve(m_words.size());
  m_freqMass = 1;
  for (uint32_t i = 0; i < (uint32_t)m_words.size(); ++i) {
    if (m_words[i].syls.empty()) continue;
    m_exact[SeqKey(m_words[i].syls)].push_back(i);
    m_freqMass += m_words[i].freq;
  }
}

void Dict::InsertSorted(std::vector<uint32_t>& bucket, uint32_t idx) {
  const uint32_t f = m_words[idx].freq;
  auto it = bucket.begin();
  for (; it != bucket.end(); ++it) {
    if (m_words[*it].freq < f) break;
  }
  bucket.insert(it, idx);
}

void Dict::SortIndexes() {
  auto byFreq = [&](uint32_t a, uint32_t b) {
    if (m_words[a].freq != m_words[b].freq) return m_words[a].freq > m_words[b].freq;
    return a < b;
  };
  for (auto& b : m_buckets) std::sort(b.begin(), b.end(), byFreq);
  for (auto& kv : m_jianpin) std::sort(kv.second.begin(), kv.second.end(), byFreq);
  // 精确匹配保持入库顺序：JoinPhrase 在词频打平时取 v[0]，按词频重排会改首选。
  for (auto& kv : m_exact) std::sort(kv.second.begin(), kv.second.end());
  m_sylWeight.assign(m_syllables.size(), 0);
  for (auto& v : m_sylByFirst) v.clear();
  for (uint16_t id = 0; id < (uint16_t)m_syllables.size(); ++id) {
    const std::wstring& t = m_syllables[id];
    if (t.empty()) continue;
    wchar_t c = t[0];
    if (c >= L'A' && c <= L'Z') c = (wchar_t)(c + 32);
    if (c >= L'a' && c <= L'z') m_sylByFirst[c - L'a'].push_back(id);
    if (id < m_buckets.size() && !m_buckets[id].empty())
      m_sylWeight[id] = m_words[m_buckets[id].front()].freq;
  }
}

void Dict::FinishIndex() {
  RebuildExact();
  SortIndexes();
  m_indexed = true;
}

void Dict::SetWordCache(uint32_t idx, const std::wstring& simp, uint32_t minCharFreq) {
  if (idx >= m_words.size()) return;
  m_words[idx].simp = simp;
  m_words[idx].minCharFreq = minCharFreq;
}

const std::wstring& Dict::SimpText(uint32_t idx) const {
  const DictWord& w = m_words[idx];
  return w.simp.empty() ? w.text : w.simp;
}

void Dict::SyllablesWithPrefix(const std::wstring& prefix, std::vector<uint16_t>& out) const {
  out.clear();
  if (prefix.empty()) return;
  wchar_t c = prefix[0];
  if (c >= L'A' && c <= L'Z') c = (wchar_t)(c + 32);
  if (c < L'a' || c > L'z') return;
  for (uint16_t id : m_sylByFirst[c - L'a']) {
    const std::wstring& t = m_syllables[id];
    if (t.size() >= prefix.size() && t.compare(0, prefix.size(), prefix) == 0) out.push_back(id);
  }
}

uint32_t Dict::SyllableWeight(uint16_t id) const {
  return id < m_sylWeight.size() ? m_sylWeight[id] : 0;
}

uint16_t Dict::SyllableId(const std::wstring& s) const {
  auto it = m_sylId.find(s);
  return it == m_sylId.end() ? 0xFFFF : it->second;
}

bool Dict::AddWord(const std::wstring& text, const std::vector<uint16_t>& syls, uint32_t freq) {
  if (!m_loaded || text.empty() || syls.empty()) return false;
  for (uint16_t s : syls)
    if (s >= m_syllables.size()) return false; // 先校验，别把半边状态写进去
  // 同一个词（文本与音节序列都相同）已经在词典里时：**只把词频抬到更高的那个**，不追加重复项。
  // 必须这样做：Build 里最后会按文本去重、并保留"先出现"的那条，而词典里的条目总在
  // extra.txt 之前 —— 于是补词表给**已有词**提的词频会被整条丢掉。
  // 实测：我是/星期（词典里没有）提词频有效，先/谢谢（词典里已有）提词频完全无效。
  if (m_indexed) {
    auto it = m_exact.find(SeqKey(syls));
    if (it != m_exact.end()) {
      for (uint32_t idx : it->second) {
        if (m_words[idx].text == text) {
          if (freq > m_words[idx].freq) {
            m_words[idx].freq = freq;
            SortIndexes();
          }
          return true;
        }
      }
    }
  } else {
    for (uint32_t idx : m_buckets[syls[0]]) {
      const DictWord& w = m_words[idx];
      if (w.text == text && w.syls == syls) {
        if (freq > w.freq) m_words[idx].freq = freq;
        return true;
      }
    }
  }
  DictWord w;
  w.text = text;
  w.syls = syls;
  w.freq = freq;
  const uint32_t idx = (uint32_t)m_words.size();
  m_words.push_back(w);
  if (syls[0] >= m_buckets.size()) m_buckets.resize(m_syllables.size());
  std::string ini;
  for (uint16_t s : syls) {
    const std::wstring& t = m_syllables[s];
    if (!t.empty()) ini += (char)(t[0] >= 'A' && t[0] <= 'Z' ? t[0] + 32 : t[0]);
  }
  if (m_indexed) {
    InsertSorted(m_buckets[syls[0]], idx);
    if (!ini.empty()) InsertSorted(m_jianpin[ini], idx);
    {
      auto& exact = m_exact[SeqKey(syls)];
      auto it = exact.begin();
      for (; it != exact.end(); ++it)
        if (*it > idx) break;
      exact.insert(it, idx);
    }
    m_freqMass += freq;
    if (syls[0] < m_sylWeight.size() && freq > m_sylWeight[syls[0]]) m_sylWeight[syls[0]] = freq;
  } else {
    m_buckets[syls[0]].push_back(idx);
    if (!ini.empty()) m_jianpin[ini].push_back(idx);
  }
  return true;
}

void Dict::QueryExact(const std::vector<uint16_t>& seq, std::vector<uint32_t>& out) const {
  if (seq.empty() || seq.size() > 12) return;
  if (m_indexed) {
    auto it = m_exact.find(SeqKey(seq));
    if (it == m_exact.end()) return;
    out.insert(out.end(), it->second.begin(), it->second.end());
    return;
  }
  if (m_buckets.empty()) return;
  for (uint32_t idx : m_buckets[seq[0]]) {
    const DictWord& w = m_words[idx];
    if (w.syls.size() != seq.size()) continue;
    bool eq = true;
    for (size_t k = 0; k < seq.size(); ++k)
      if (w.syls[k] != seq[k]) { eq = false; break; }
    if (eq) out.push_back(idx);
  }
}

bool Dict::HasExact(const std::vector<uint16_t>& seq) const {
  if (seq.empty()) return false;
  if (m_indexed) return m_exact.find(SeqKey(seq)) != m_exact.end();
  std::vector<uint32_t> tmp;
  QueryExact(seq, tmp);
  return !tmp.empty();
}

static bool StartsWithSyls(const DictWord& w, const std::vector<uint16_t>& seq) {
  if (w.syls.size() < seq.size()) return false;
  for (size_t k = 0; k < seq.size(); ++k)
    if (w.syls[k] != seq[k]) return false;
  return true;
}

void Dict::QueryPrefix(const std::vector<uint16_t>& seq, int maxOut, std::vector<uint32_t>& out) const {
  if (seq.empty() || m_buckets.empty()) return;
  for (uint32_t idx : m_buckets[seq[0]]) {
    const DictWord& w = m_words[idx];
    if (w.syls.size() > seq.size() && StartsWithSyls(w, seq)) {
      out.push_back(idx);
      if ((int)out.size() >= maxOut) return;
    }
  }
}

void Dict::QueryPartial(const std::vector<uint16_t>& seq, const std::string& tail, int maxOut,
                        std::vector<uint32_t>& out) const {
  if (seq.empty() || tail.empty() || m_buckets.empty()) return;
  for (uint32_t idx : m_buckets[seq[0]]) {
    const DictWord& w = m_words[idx];
    if (w.syls.size() != seq.size() + 1) continue;
    bool eq = true;
    for (size_t k = 0; k < seq.size(); ++k)
      if (w.syls[k] != seq[k]) { eq = false; break; }
    if (!eq) continue;
    const std::wstring& next = m_syllables[w.syls[seq.size()]];
    if (next.size() < tail.size()) continue;
    bool pref = true;
    for (size_t k = 0; k < tail.size(); ++k)
      if ((wchar_t)tail[k] != next[k]) { pref = false; break; }
    if (pref) {
      out.push_back(idx);
      if ((int)out.size() >= maxOut) return;
    }
  }
}

void Dict::QueryJianpin(const std::string& initials, int maxOut, std::vector<uint32_t>& out) const {
  auto it = m_jianpin.find(initials);
  if (it == m_jianpin.end()) return;
  for (uint32_t idx : it->second) {
    out.push_back(idx);
    if ((int)out.size() >= maxOut) return;
  }
}
