// nysrf_engine.h —— Linux 侧的引擎门面。
//
// 目标：让 fcitx5 插件和命令行工具用**同一套**接口访问引擎核心，
// 而这个核心与 Windows 版共用 engine.cpp / dict.cpp / bigram.cpp 的算法。
#pragma once

#include <memory>
#include <string>
#include <vector>

// 一个候选
struct NysrfCand {
  std::wstring text;
  std::wstring comment;
};

// 一次按键/查询的结果
struct NysrfResult {
  bool composing = false;   // 是否正在组合
  bool english = false;     // 英文模式
  std::wstring comp;        // 组合串（拼音字母）
  std::vector<NysrfCand> cands;
  int pageIndex = 0;
  int pageCount = 0;
  int selCand = 0;
  std::wstring commit;      // 本次要直接上屏的文字
  int selStart = 0;         // 组合串里被选中的区间（拼音分段高亮）
  int selEnd = 0;
};

class NysrfEngine {
 public:
  NysrfEngine();
  ~NysrfEngine();
  NysrfEngine(const NysrfEngine&) = delete;
  NysrfEngine& operator=(const NysrfEngine&) = delete;

  // 加载词库。dataDir 下需要 dict.bin / extra.txt / charfreq.txt / bigram.bin
  bool Load(const std::string& dataDir);

  // 用户配置（~/.config/nysrf/nysrf.conf）读写
  bool LoadConfig();
  bool SaveConfig();

  // 字母/数字键（ASCII vk：'A'..'Z' '0'..'9' 及其它）
  NysrfResult Key(char vk, bool shift, bool ctrl, bool alt, bool caps);
  // 功能键：VK_BACK / VK_ESCAPE / VK_SPACE / VK_RETURN / VK_LEFT / VK_RIGHT / VK_UP / VK_DOWN / VK_PRIOR / VK_NEXT
  NysrfResult Special(int vk);

  // 中/英切换、清空组合
  void ToggleEnglish();
  bool English() const;
  void Reset();

 private:
  struct Impl;
  std::unique_ptr<Impl> m_impl;
};

// 常用虚拟键码（Linux 侧不引 windows.h，这里给最小集合）
enum NysrfVk {
  NVK_BACK = 0x08,
  NVK_RETURN = 0x0D,
  NVK_ESCAPE = 0x1B,
  NVK_SPACE = 0x20,
  NVK_PRIOR = 0x21,
  NVK_NEXT = 0x22,
  NVK_LEFT = 0x25,
  NVK_UP = 0x26,
  NVK_RIGHT = 0x27,
  NVK_DOWN = 0x28,
};
