#pragma once
#include "server/engine.h"
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

extern const size_t kMaxAll;

const wchar_t* ChinesePunct(UINT vk, bool shift);
std::wstring ToTradSh(const EngineShared* sh, const std::wstring& s);
void XformOut(const EngineShared* sh, std::wstring* s);
void CopyCands(NysrfResp* out, const std::vector<Cand>& cands, const EngineShared* sh);
void SetCommit(NysrfResp* out, const std::wstring& text, const EngineShared* sh);
bool IsCommonText(const std::wstring& s);
std::wstring FormatNum(double v);
std::wstring UserDataDir();
void SaveUserWords(EngineShared* sh);
size_t ReadTsv(const std::wstring& path, std::vector<std::pair<std::string, uint32_t>>* out);
void ReadMap2(const std::wstring& path, std::unordered_map<std::wstring, std::wstring>* out);
size_t LoadWordList(const std::wstring& path, Dict* dict,
                    std::vector<std::pair<std::wstring, std::wstring>>* learned);

extern const char* const kQwertyAdj[26];
extern const wchar_t* const kFuzzyInit[6][2];
bool SplitSyllable(const std::wstring& syl, std::wstring& ini, std::wstring& fin);
bool FuzzyFinalOf(const std::wstring& fin, std::wstring& alt);
