#pragma once
#include <windows.h>
#include <string>
#include <vector>
#include <unordered_map>

// dict.bin 加载与查询（格式见 README「词库」一节；音节 id 为 u16）
struct DictWord {
  std::wstring text;
  std::vector<uint16_t> syls;
  uint32_t freq = 1;
  std::wstring simp;          // 加载后缓存的简体文本
  uint32_t minCharFreq = 0;   // 各字最小语料频次，WordScore 热路径直接用
};

class Dict {
public:
  bool Load(const wchar_t* path);
  bool Loaded() const { return m_loaded; }
  uint32_t WordCount() const { return (uint32_t)m_words.size(); }

  const std::vector<std::wstring>& syllables() const { return m_syllables; }
  uint16_t SyllableId(const std::wstring& s) const;
  const std::wstring& SyllableText(uint16_t id) const { return m_syllables[id]; }
  const DictWord& Word(uint32_t idx) const { return m_words[idx]; }

  // seq 的完全匹配词
  void QueryExact(const std::vector<uint16_t>& seq, std::vector<uint32_t>& out) const;
  // 以 seq 为前缀的词（联想提示）
  void QueryPrefix(const std::vector<uint16_t>& seq, int maxOut, std::vector<uint32_t>& out) const;
  // 前 seq.size() 个音节全配 + 下一音节文本以 tail 开头
  void QueryPartial(const std::vector<uint16_t>& seq, const std::string& tail, int maxOut,
                    std::vector<uint32_t>& out) const;
  // 简拼：音节首字母序列
  void QueryJianpin(const std::string& initials, int maxOut, std::vector<uint32_t>& out) const;
  // seq 是否存在完全匹配的词
  bool HasExact(const std::vector<uint16_t>& seq) const;

  // 追加一个词（补充词表 data/extra.txt 用）。音节必须都已存在，否则返回 false。
  // 会同时维护首音节桶和简拼索引，保证新词能被正常检索到。
  bool AddWord(const std::wstring& text, const std::vector<uint16_t>& syls, uint32_t freq);
  // extra.txt / userwords 全部加完后调用：桶和简拼按词频降序，精确匹配走哈希。
  void FinishIndex();
  void SetWordCache(uint32_t idx, const std::wstring& simp, uint32_t minCharFreq);
  const std::wstring& SimpText(uint32_t idx) const;
  void SyllablesWithPrefix(const std::wstring& prefix, std::vector<uint16_t>& out) const;
  uint32_t SyllableWeight(uint16_t id) const;
  uint64_t FreqMass() const { return m_freqMass; }

private:
  static std::string SeqKey(const std::vector<uint16_t>& seq);
  void RebuildExact();
  void SortIndexes();
  void InsertSorted(std::vector<uint32_t>& bucket, uint32_t idx);

  bool m_loaded = false;
  bool m_indexed = false;
  uint64_t m_freqMass = 1;
  std::vector<std::wstring> m_syllables;
  std::unordered_map<std::wstring, uint16_t> m_sylId;
  std::vector<DictWord> m_words;
  std::vector<std::vector<uint32_t>> m_buckets;                     // 首音节 id → 词索引
  std::unordered_map<std::string, std::vector<uint32_t>> m_jianpin; // 首字母串 → 词索引
  std::unordered_map<std::string, std::vector<uint32_t>> m_exact;   // 音节序列 → 词索引
  std::vector<uint16_t> m_sylByFirst[26];
  std::vector<uint32_t> m_sylWeight;
};
