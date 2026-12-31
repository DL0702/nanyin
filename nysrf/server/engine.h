#pragma once
#include "common/ipc.h"
#include <map>
#include "server/dict.h"
#include "server/bigram.h"
#include <string>
#include <unordered_map>
#include <vector>

// 引擎 v2：真实词库（dict.bin）+ 简拼 + 短语拼接 + 用户词自学习
struct Cand {
  std::wstring text;
  std::wstring comment; // 余下拼音提示，可空
};

// ---- 共享数据：整个进程只有一份 ----
struct Engine; // EngineShared::shiftPendingSession 指回会话（定义在下方）
// 词库/字频很大（dict.bin 2.6MB + 索引），**绝不能按客户端连接复制**。
// 加载完成后 dict/charFreq 只读，可被多个会话并发读；
// boost（用户词，自学习写入）会被 Learn 改，由 server 侧的临界区串行化。
struct EngineShared {
  Dict dict;
  Bigram bigram;                             // 词级 bigram：P(后词|前词)，整句重建选词用
  std::unordered_map<std::wstring, uint32_t> boost;    // 用户词 → 次数
  // 【按「词+音节」记录的 boost】key = 词 + @ + 音节 id 序列
  // 解决：时候(shihou)被选过 6 次，却把 shifou 的首选也顶成了「时候」。
  // 只影响评分（WordScore / 末道排序），其它地方仍用上面的 boost，完全兼容。
  std::unordered_map<std::wstring, uint32_t> boostSyl;
  // 当前输入的音节 key（如 "401,119"），供 Learn / WordScore 拼 boostSyl 的键
  std::wstring m_curSylKey;
  // 用户词 → 最近一次使用的序号（单调递增）。排序时"次数相同"就用它决定先后：
  // 刚用过的排前面。只活在内存里 —— 重启后退化为按次数+基础分，可接受。
  std::unordered_map<std::wstring, uint32_t> lastUse;
  uint32_t useSeq = 0;                                 // 使用序号计数器
  std::unordered_map<std::wstring, uint32_t> charFreq; // 单字 → 语料频次
  std::unordered_map<wchar_t, uint32_t> charFreqCh;    // 同上，按字符索引，避免热路径分配
  // 【按读音的常用度】key = 字@音节，value = 该读音在这个字里的常用排名
  // 0 = 该字最常用读音，1 = 第二常用…（由 pypinyin 生成 data/readingrank.txt）
  // 用途：charFreq 是按字统计的，多音字的整字字频会全算到罕见读音上，
  // 导致「见」在 xian 下压过「先」。这里给非首读音按排名降权。
  std::unordered_map<std::wstring, uint32_t> readingRank;
  std::wstring userDictPath;
  std::wstring userBigramPath;               // bigram 用户学习叠加 data\user_bigram.bin
  // 自动学到的新词（词, 拼音空格分隔）。extra.txt 是手工维护的补词表，
  // 这份是引擎按**使用记录**自动长出来的，落盘到 dataDir\userwords.txt。
  std::wstring userWordsPath;
  std::vector<std::pair<std::wstring, std::wstring>> learnedWords;
  // 英文候选词表（data/enwords.txt）。**按词频降序**：前缀查询顺序扫、取前 N 个命中即可，
  // 天然"最常用优先"，不必再排序。词表缺失就退化为不做英文联想。
  std::vector<std::pair<std::string, uint32_t>> enWords;
  // 繁->简：逐字表 + 词组表（词组优先，消歧用，如 乾隆->乾隆 覆盖逐字表的 乾->干）。
  // 词库是 luna_pinyin（朙月拼音，繁体）、语料也偏繁，不转换的话 `yu` 的首选会是"與"
  // 而不是"与"—— 简体字被繁体同音字挤到 90 个候选之外。
  std::unordered_map<wchar_t, wchar_t> t2s;
  std::unordered_map<std::wstring, std::wstring> t2sPhrases;
  size_t t2sMaxLen = 0;
  // 简->繁：**输出层**转换用（属性设置「简体/繁体」选繁体时，候选与上屏转繁体）。
  // 数据同源 OpenCC（STCharacters/STPhrases），词组优先、逐字兜底。
  std::unordered_map<wchar_t, wchar_t> s2t;
  std::unordered_map<std::wstring, std::wstring> s2tPhrases;
  size_t s2tMaxLen = 0;
  // 输出形态开关（属性设置页可切，注册表持久化）：
  //   traditional     简体/繁体 —— 候选与上屏经 s2t 转繁体
  //   fullWidth       半角/全角 —— 上屏文本里的 ASCII 转全角（空格->U+3000）
  //   defaultEnglish  中文/英文 —— 新会话（新管道连接）的初始中英态
  bool traditional = false;
  bool fullWidth = false;
  bool defaultEnglish = false;
  // 英文联想开关（托盘菜单 / HKCU\Software\nysrf 的 EnSuggest）。关掉后英文模式
  // 恢复成"一律直通"，不再走联想组合。放共享数据里，托盘一改下一个键就生效。
  bool enSuggest = false; // 默认关闭英文联想
  // 模糊音开关（托盘/注册表可切）。打开后 z↔zh、n↔l、an↔ang 等等价音节
  // 会参与查询（主查询结果不足时才启用，避免正常输入被噪声稀释）。
  bool fuzzy = true;
  // u 模式（拆字）查找表：部件拼音（空格分隔）-> 汉字列表
  std::map<std::wstring, std::vector<std::wstring>> chaizi;
  // 键 -> 部件字符（用于 u 模式在组合串里显示「u 木木」）
  std::map<std::wstring, std::wstring> chaiziComp;
  // 字 -> 它自己的部件（相 -> 木目）：候选右侧小字显示用
  std::map<wchar_t, std::wstring> chaiziOwn;
  // 词库错误读音黑名单：字 -> 不该挂的音节（见 data/badpinyin.txt）
  // dict.bin 来自 luna_pinyin 繁体源，会把 碎 挂到 cui、碎 挂到 sui 同时也挂 cui 等。
  std::map<wchar_t, std::vector<uint16_t>> badPinyin;   // 字 -> 错误音节 id
  // 双拼输入（小鹤方案）：开启后 raw 会先被 ExpandShuangpin 还原成全拼
  bool shuangpin = false;
  // Shift 独击切中/英的"按下兜底"：Chromium 类应用（Edge/WebView2/ZCode 实测）只把
  // Shift 按下转发给 TIP、抬起根本不来；记事本类则相反（只有抬起）。抬起路径在
  // Engine::OnKey 里直接切；按下路径由主窗口定时器调 NysrfShiftTimerTick() 兜底。
  volatile DWORD shiftPendingAt = 0;     // 收到 Shift-down 的 GetTickCount()，0=无待决
  Engine* shiftPendingSession = nullptr; // 待决属于哪个会话（多应用同按只认最后一个）
  // 最近一次鼠标按键/滚轮的 GetTickCount（主窗口低级鼠标钩子写入）。
  // Shift 独击切换必须排除"Shift+鼠标选择"：按住 Shift 拖选/点选文件时，
  // 不产生任何字母按键，光看键盘会把它当成"单击 Shift"而误切英文。
  volatile DWORD lastMouseTick = 0;
  // 候选窗布局：横排时组合中的 ←/→ 改为移动选中项并自动跨页（候选从左到右排，
  // 方向键跟着候选走）；竖排仍是 ←/→ 移拼音光标。托盘菜单/注册表 layout 驱动。
  bool horizontal = true;
  // 学习数据待落盘标记。按键路径只改内存并置位，真正写盘由后台线程做。
  // 位：1=userdict  2=user_bigram  4=userwords
  volatile DWORD persistDirty = 0;
};

enum {
  NYSRF_PERSIST_DICT = 1,
  NYSRF_PERSIST_BIGRAM = 2,
  NYSRF_PERSIST_WORDS = 4,
};

// Windows 服务进程：绑定引擎锁后启动后台落盘线程。Linux 保持同步写盘。
void EngineSetPersistLock(void (*lock)(), void (*unlock)());
void EngineScheduleUserPersist(EngineShared* sh, unsigned flags);
void EngineFlushUserData(EngineShared* sh);
void EngineStartUserPersist(EngineShared* sh);
void EngineStopUserPersist();

// 加载共享数据（进程启动时调用一次）。dataDir 下应有 dict.bin / userdict.txt /
// charfreq.txt / enwords.txt / t2s.txt / t2s_phrases.txt，缺哪个降级哪项功能。
bool EngineLoadShared(EngineShared* sh, const std::wstring& dataDir);

// ---- 会话：IME 的"组合态" ----
// **每个客户端连接一份**。这样 A 打了一半的拼音不会串进 B 的上屏
// （曾经是全局单例，实测表现为一次上屏里混进上一次会话残留的 "吶喊"）。
struct Engine {
  EngineShared* sh = nullptr; // 指向进程内唯一的共享数据

  // 每屏候选数：必须与 ipc.h 的 NysrfResp::cand[9] 一致
  static const int kPageSize = 9;

  bool composing = false;
  bool english = false;
  // Chromium/Electron 类宿主只送 Shift 按下、不送抬起：server 的 Shift 定时器
  // 确认「组合中按了一下 Shift」后，把要把 raw 当英文上屏的文本挂在这里。
  // 下一次按键请求的回复带上 passThrough+commit，由 DLL 负责上屏并把键交还应用。
  bool pendingShiftEnglish = false;
  std::wstring pendingShiftText;
  // Shift 独击切中/英的"组合键"判据：最近一次 Shift+键（如 Shift+A）的 GetTickCount。
  // 500ms 内发生过 Shift 组合，Shift 抬起就不切模式。不存 Shift-down 的按下状态：
  // 实测不少应用（记事本/ZCode）只把 Shift 抬起转发给 TIP，按下根本不来。
  DWORD lastShiftedKeyTick = 0;
  // 定时器兜底刚自动切换的时刻：抬起事件姗姗来迟时（长按 Shift 再松开）避免二次翻转。
  DWORD lastAutoToggleTick = 0;
  std::wstring raw;      // 原始字母串（含 '）
  size_t cursor = 0;     // raw 里的插入点(0..raw.size())：←/→ 移它，之后输入插在它这里
  std::vector<Cand> cur; // 当前页候选（数字 1-9 选词用）
  std::vector<Cand> all; // 本次组合的全部候选（翻页用，已排序去重）
  int page = 0;          // 当前页码（0 基）
  int selCand = 0;       // 本页里选中的候选下标（0 基）：↑/↓ 移动它，空格上屏它
  // 成对引号的开合状态（bit0=单引号，bit1=双引号）。
  // 故意不随 Reset() 清空：Reset 每次上屏都会调，清了就永远只有左引号。
  int quoteOpen = 0;

  void OnKey(const NysrfKeyReq& k, NysrfResp* out);
  void TypeString(const char* keys); // 逐字符喂入（自检用）
  std::vector<Cand> TestQuery(const char* pinyin); // 文本→候选（自检用，纯转换）
  void Snapshot(NysrfResp* out);
  void Reset();

  int PageCount() const {
    return all.empty() ? 1 : (int)((all.size() + (size_t)kPageSize - 1) / kPageSize);
  }

private:
  void Build(NysrfResp* out);
  void BuildImpl(NysrfResp* out);   // 双拼包装：内部临时展开，不改 raw
  void BuildEnglish(NysrfResp* out); // 英文模式：按字母前缀从词频表取候选
  void SlicePage(NysrfResp* out); // 按 page 从 all 切出 cur 并写进 out
  void Segment(const std::wstring& s, std::vector<uint16_t>& seq, std::string& tail) const;
  bool SegmentAlt(const std::vector<uint16_t>& seq, std::vector<uint16_t>& alt) const;
  std::wstring JoinPhrase(const std::vector<uint16_t>& seq) const;
  std::wstring GroupDisplay(size_t* dispCursor = nullptr) const;
public:
  std::wstring ToSimp(const std::wstring& s) const; // 繁->简（词组优先，再逐字）
private:
  void MixQuery(const std::wstring& s, std::vector<Cand>& out) const; // 混合简拼联想（输出文本候选）
  void AppendDynamicCands(const std::vector<uint16_t>& seq); // 日期/单位/农历等查询时动态候选
  void Learn(const std::wstring& word);
  void SaveUserDict();
  std::wstring BuildSentence(const std::vector<uint16_t>& seq) const; // 整句 DP 最优路径
  uint32_t WordScore(uint32_t idx) const; // freq+boost+字频下限（排序与整句 DP 共用）
  void FuzzyVariants(const std::vector<uint16_t>& seq,
                     std::vector<std::vector<uint16_t>>& out) const; // 模糊音等价音节序列
  void CorrectRaw(std::vector<Cand>& out); // QWERTY 邻键纠错（常规查询全空时兜底）
  // 这次组合里"词组拼接"拼出来的词（词典里没有的）。用户采纳它就记进自动词表 ——
  // 只认 JoinPhrase 的产物，避免把联想出来的长词按错误的音节序列记下来。
  std::wstring m_joinText;
  std::vector<uint16_t> m_joinSeq;
  // 【部分上屏】分段选词时累积已上屏的文字，以及这次整串输入对应的原始拼音。
  // 组合彻底结束（raw 变空）时把 (原始拼音 -> 累积文字) 学成一个词组。
  std::wstring m_partialText;
  std::wstring m_partialPinyin;
  bool exactHit = false; // 这次组合有没有完全匹配词（智能纠错的触发条件）
};
