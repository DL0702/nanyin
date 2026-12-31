#pragma once
#include <string>
#include <unordered_map>
#include <vector>

// 词级 bigram：P(后词 | 前词)。给 BuildSentence 的"段内选词"提供相邻搭配概率，
// 让它能分清同音字（吃饭吧 vs 吃饭八）—— 搜狗等语言模型输入法的核心机制。
//
// 数据源：data/bigram.bin（由 tools/build-bigram.py 用 jieba 分语料统计生成）。
// 用户学习（③）：用户上屏时对文本贪心分词取相邻词对，AddPair() 累加到 overlay，
// 并 SaveUser() 持久化；查询时 base + overlay 合并概率，越用越准。
class Bigram {
public:
  bool Load(const std::wstring& path);         // base bigram.bin（只读）
  bool LoadUser(const std::wstring& path);     // 用户 overlay (user_bigram.bin)
  void SaveUser(const std::wstring& path) const;
  // 后台落盘用：先在锁内拷出 overlay，再在锁外写文件。
  void CopyUserOverlay(
      std::unordered_map<std::wstring, std::unordered_map<std::wstring, uint32_t>>* pairs,
      std::unordered_map<std::wstring, uint32_t>* totals) const;
  static void SaveUserOverlay(
      const std::wstring& path,
      const std::unordered_map<std::wstring, std::unordered_map<std::wstring, uint32_t>>& pairs);
  void ClearUser();                            // 清空 overlay（不落盘）
  bool loaded() const { return !words_.empty(); }

  // P(w2|w1)，(base+user) 合并；查不到返回 0
  float Prob(const std::wstring& w1, const std::wstring& w2) const;
  // 引擎用：λ·log P(w2|w1)；P<=0 时返回 0（降级，不劣化）
  float Adj(const std::wstring& w1, const std::wstring& w2) const;
  // 【history 回退】w1 查不到时，依次尝试 w1 的最长后缀，返回首个命中的 Adj。
  // 用于阶段2 选字：整段 leftWord 常不在 jieba 词表，但其末字/末词在（多少钱→钱→一斤）。
  // 搜狗式语言模型的词边界 history。
  float AdjF(const std::wstring& w1, const std::wstring& w2) const;
  void AddPair(const std::wstring& w1, const std::wstring& w2, uint32_t d = 1);

  void SetLambda(double l) { lambda_ = l; }
  double lambda() const { return lambda_; }

  // ③用户学习辅助：text 是否在（base+user）词表里；贪心正向最长匹配切词
  bool IsWord(const std::wstring& w) const;
  std::vector<std::wstring> Cut(const std::wstring& text) const;

private:
  struct Entry {
    std::vector<std::pair<uint32_t, uint32_t>> nxt; // (w2id, count)
    uint32_t total = 0;
  };
  uint32_t BaseCount(uint32_t w1id, uint32_t w2id) const;

  std::vector<std::wstring> words_;              // 词表（含 base 与可写的词）
  std::unordered_map<std::wstring, uint32_t> wid_;
  std::vector<Entry> ents_;
  double lambda_ = 2.0;

  // 用户 overlay：增量记"用户用过的相邻词对"
  std::unordered_map<std::wstring, std::unordered_map<std::wstring, uint32_t>> u_pairs_;
  std::unordered_map<std::wstring, uint32_t> u_total_;
};
