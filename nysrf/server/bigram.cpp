#include "server/bigram.h"
#include <algorithm>
#include <cstdio>
#include <cmath>
#include <cstring>

bool Bigram::Load(const std::wstring& path) {
  words_.clear();
  wid_.clear();
  ents_.clear();
  u_pairs_.clear();
  u_total_.clear();
  FILE* f = _wfopen(path.c_str(), L"rb");
  if (!f) return false;
  char magic[4];
  uint32_t nWords = 0, nRecs = 0;
  if (fread(magic, 1, 4, f) != 4 || memcmp(magic, "NYBG", 4) != 0 ||
      fread(&nWords, 4, 1, f) != 1 || fread(&nRecs, 4, 1, f) != 1) {
    fclose(f);
    return false;
  }
  words_.resize(nWords);
  for (uint32_t i = 0; i < nWords; ++i) {
    uint8_t len = 0;
    if (fread(&len, 1, 1, f) != 1) { fclose(f); return false; }
    std::wstring w( (size_t)len / 2, L'\0' );
    if (len && fread(&w[0], 2, len / 2, f) != len / 2) { fclose(f); return false; }
    words_[i] = w;
    wid_[w] = i;
  }
  ents_.assign(nWords, Entry());
  for (uint32_t r = 0; r < nRecs; ++r) {
    uint32_t w1 = 0, total = 0, n = 0;
    if (fread(&w1, 4, 1, f) != 1 || fread(&total, 4, 1, f) != 1 ||
        fread(&n, 4, 1, f) != 1 || w1 >= nWords) { fclose(f); return false; }
    ents_[w1].total = total;
    ents_[w1].nxt.resize(n);
    for (uint32_t k = 0; k < n; ++k) {
      uint32_t w2 = 0, c = 0;
      if (fread(&w2, 4, 1, f) != 1 || fread(&c, 4, 1, f) != 1 || w2 >= nWords) {
        fclose(f); return false;
      }
      ents_[w1].nxt[k] = {w2, c};
    }
  }
  fclose(f);
  return true;
}

bool Bigram::LoadUser(const std::wstring& path) {
  u_pairs_.clear();
  u_total_.clear();
  FILE* f = _wfopen(path.c_str(), L"rb");
  if (!f) return false;
  char magic[4];
  uint32_t nWords = 0, nRecs = 0;
  if (fread(magic, 1, 4, f) != 4 || memcmp(magic, "NYBU", 4) != 0 ||
      fread(&nWords, 4, 1, f) != 1 || fread(&nRecs, 4, 1, f) != 1) {
    fclose(f);
    return false;
  }
  std::vector<std::wstring> uw(nWords);
  std::unordered_map<std::wstring, uint32_t> uwid;
  for (uint32_t i = 0; i < nWords; ++i) {
    uint8_t len = 0;
    if (fread(&len, 1, 1, f) != 1) { fclose(f); return false; }
    std::wstring w((size_t)len / 2, L'\0');
    if (len && fread(&w[0], 2, len / 2, f) != len / 2) { fclose(f); return false; }
    uw[i] = w;
    uwid[w] = i;
  }
  for (uint32_t r = 0; r < nRecs; ++r) {
    uint32_t w1 = 0, total = 0, n = 0;
    if (fread(&w1, 4, 1, f) != 1 || fread(&total, 4, 1, f) != 1 ||
        fread(&n, 4, 1, f) != 1 || w1 >= nWords) { fclose(f); return false; }
    u_total_[uw[w1]] = total;
    auto& m = u_pairs_[uw[w1]];
    for (uint32_t k = 0; k < n; ++k) {
      uint32_t w2 = 0, c = 0;
      if (fread(&w2, 4, 1, f) != 1 || fread(&c, 4, 1, f) != 1 || w2 >= nWords) {
        fclose(f); return false;
      }
      m[uw[w2]] = c;
    }
  }
  fclose(f);
  return true;
}

void Bigram::CopyUserOverlay(
    std::unordered_map<std::wstring, std::unordered_map<std::wstring, uint32_t>>* pairs,
    std::unordered_map<std::wstring, uint32_t>* totals) const {
  if (pairs) *pairs = u_pairs_;
  if (totals) *totals = u_total_;
}

void Bigram::SaveUser(const std::wstring& path) const {
  SaveUserOverlay(path, u_pairs_);
}

void Bigram::SaveUserOverlay(
    const std::wstring& path,
    const std::unordered_map<std::wstring, std::unordered_map<std::wstring, uint32_t>>& pairs) {
  if (pairs.empty()) {
    _wremove(path.c_str());
    return;
  }
  // 把用户键（wstring）收集起来，统一编号后写与 base 相同的词表 + 记录结构
  std::vector<std::wstring> words;
  std::unordered_map<std::wstring, uint32_t> wid;
  auto idOf = [&](const std::wstring& w) -> uint32_t {
    auto it = wid.find(w);
    if (it != wid.end()) return it->second;
    uint32_t id = (uint32_t)words.size();
    words.push_back(w);
    wid[w] = id;
    return id;
  };
  struct R { uint32_t w1; uint32_t total; std::vector<std::pair<uint32_t, uint32_t>> nxt; };
  std::vector<R> recs;
  for (auto& kv : pairs) {
    R r;
    r.w1 = idOf(kv.first);
    r.total = 0;
    for (auto& c2 : kv.second) {
      if (c2.second == 0) continue;
      r.nxt.push_back({idOf(c2.first), c2.second});
      r.total += c2.second;
    }
    if (!r.nxt.empty()) recs.push_back(std::move(r));
  }
  FILE* f = _wfopen(path.c_str(), L"wb");
  if (!f) return;
  fwrite("NYBU", 1, 4, f);
  uint32_t nw = (uint32_t)words.size(), nr = (uint32_t)recs.size();
  fwrite(&nw, 4, 1, f);
  fwrite(&nr, 4, 1, f);
  for (auto& w : words) {
    uint8_t len = (uint8_t)(w.size() * 2);
    fwrite(&len, 1, 1, f);
    fwrite(w.c_str(), 2, w.size(), f);
  }
  for (auto& r : recs) {
    fwrite(&r.w1, 4, 1, f);
    fwrite(&r.total, 4, 1, f);
    uint32_t n = (uint32_t)r.nxt.size();
    fwrite(&n, 4, 1, f);
    for (auto& e : r.nxt) {
      fwrite(&e.first, 4, 1, f);
      fwrite(&e.second, 4, 1, f);
    }
  }
  fclose(f);
}

void Bigram::ClearUser() {
  u_pairs_.clear();
  u_total_.clear();
}

uint32_t Bigram::BaseCount(uint32_t w1id, uint32_t w2id) const {
  if (w1id >= ents_.size()) return 0;
  for (auto& e : ents_[w1id].nxt)
    if (e.first == w2id) return e.second;
  return 0;
}

float Bigram::Prob(const std::wstring& w1, const std::wstring& w2) const {
  auto ita = wid_.find(w1);
  uint32_t b1 = 0, b2 = 0;
  if (ita != wid_.end()) {
    auto itb = wid_.find(w2);
    if (itb != wid_.end()) {
      b1 = ita->second;
      b2 = itb->second;
    }
  }
  uint32_t cnt = b2 < ents_.size() && b1 < ents_.size() ? BaseCount(b1, b2) : 0;
  uint32_t tot = b1 < ents_.size() ? ents_[b1].total : 0;
  // 用户 overlay
  auto up = u_pairs_.find(w1);
  if (up != u_pairs_.end()) {
    auto it = up->second.find(w2);
    if (it != up->second.end()) cnt += it->second;
    auto ut = u_total_.find(w1);
    if (ut != u_total_.end()) tot += ut->second;
  }
  if (tot == 0) return 0.0f;
  return (float)cnt / (float)tot;
}

float Bigram::Adj(const std::wstring& w1, const std::wstring& w2) const {
  float p = Prob(w1, w2);
  if (p <= 0) return 0.0f;
  // 用 log(1+p*K)：命中即正向加分，不会像 λ·log(P) 那样把"概率<1 的真词"压成巨大负分
  //（那会把 P=0 的错误词反推上来 —— 实测 很热->很若、马上就到->马上九到）。
  // log() 单调且 >0，命中概率越高的搭配加得越多，未命中 0。
  const float K = 1000.0f;
  return (float)(lambda_ * std::log(1.0 + (double)p * K));
}

float Bigram::AdjF(const std::wstring& w1, const std::wstring& w2) const {
  if (w1.empty()) return 0.0f;
  // 【history 回退】整词 w1 查不到该后继时，依次去掉最前面的字试 w1 的后缀
  //（多少钱 → 块钱 → 钱 → 一斤）。返回第一个命中的 Adj；全不命中返回 0。
  std::wstring h = w1;
  while (!h.empty()) {
    float a = Adj(h, w2);
    if (a > 0.0f) return a;
    h = h.substr(1);
  }
  return 0.0f;
}

void Bigram::AddPair(const std::wstring& w1, const std::wstring& w2, uint32_t d) {
  if (w1.empty() || w2.empty()) return;
  u_pairs_[w1][w2] += d;
  u_total_[w1] += d;
}

bool Bigram::IsWord(const std::wstring& w) const {
  return wid_.find(w) != wid_.end();
}

std::vector<std::wstring> Bigram::Cut(const std::wstring& text) const {
  std::vector<std::wstring> out;
  size_t i = 0, n = text.size();
  while (i < n) {
    size_t lim = n - i < 6 ? n - i : 6;
    bool found = false;
    for (size_t l = lim; l >= 1; --l) {
      std::wstring w = text.substr(i, l);
      if (IsWord(w)) { out.push_back(w); i += l; found = true; break; }
    }
    if (!found) { out.push_back(text.substr(i, 1)); ++i; } // 单字保底
  }
  return out;
}
