#pragma once
// Windows 用系统头；其它平台（Linux 移植）只需要这几个基础类型。
// 注意：结构体布局必须与 Windows 一致（都是 4 字节整型），
// 这样 dict.bin 之外没有其它二进制兼容问题。
#ifdef _WIN32
#include <windows.h>
#else
#include <cstdint>
using DWORD = uint32_t;
using UINT = unsigned int;
using BYTE = uint8_t;
struct RECT { long left, top, right, bottom; };
#endif

// DLL <-> Server 命名管道协议。定长结构，版本变更时同步改两侧。
static const wchar_t* NYSRF_PIPE_NAME = L"\\\\.\\pipe\\nysrf-ipc";
static const DWORD NYSRF_PIPE_MAGIC = 0x4e595331; // 'NYS1'

enum NysrfMsgType {
  NYSRF_REQ_KEY    = 1, // 键事件（含插入点屏幕矩形）
  NYSRF_REQ_QUERY  = 2, // 无键重定位
  NYSRF_REQ_CANCEL = 3, // 组合被应用/焦点取消
  // 本输入法被激活 / 取消激活（用户切到 / 切走 nysrf）。
  // req.vkey = 1 激活、0 取消 —— 状态窗据此显示/隐藏，不再一直挂在屏幕上。
  NYSRF_REQ_ACTIVE = 4,
  NYSRF_RESP       = 64,
};

struct NysrfKeyReq {
  UINT vkey;
  UINT scan;  // 低 8 位 = 扫描码；bit8 (0x100) = caret 矩形有效。
              // DLL 取不到可靠插入点时不置位，server 据此不移动候选窗
              // （否则 {0,0,0,0} 会把候选窗摆到屏幕左上角 -> 打字闪烁）。
  BYTE down;
  BYTE shift;
  BYTE ctrl;
  BYTE alt;
  RECT caret; // 屏幕坐标插入点；无组合时为选区起点
};

struct NysrfCand {
  wchar_t text[24];
  wchar_t comment[20]; // 余下拼音提示，可空
};

struct NysrfResp {
  BOOL eat;          // DLL 是否吞键
  BOOL composing;    // 此键之后是否处于组合态
  BOOL english;      // 英文模式（DLL 缓存用于 TestKeyDown 决策）
  DWORD candCount;
  wchar_t commit[64];  // 需上屏文本，空 = 无
  wchar_t comp[64];    // 内联组合显示串（拼音）
  DWORD selStart;
  DWORD selEnd;        // comp 中高亮字符区间 [selStart, selEnd)
  NysrfCand cand[9];
  // ---- 翻页信息 ----
  // 追加在结构体末尾：前面字段的偏移保持不变，老的解析代码（例如
  // tests/e2e_pipe.py 里按 280/88 步进读候选）不需要改。结构体一变，
  // DLL 与 server 必须一起重建（客户端会校验 rh.len == sizeof(NysrfResp)）。
  DWORD pageIndex;  // 当前页（0 基）
  DWORD pageCount;  // 总页数，至少 1；>1 时候选窗会画出页码
  DWORD candTotal;  // 候选总数
  DWORD selCand;    // 选中的候选在本页里的下标（0 基）：候选窗据此画选中高亮
  // 先提交文本、再把键放给应用（DLL 侧 ApplyReply 之后返回 eat=FALSE）。
  // 协议本来只有"吞键才提交"，而英文模式需要"结束联想，但标点/方向键仍要正常输入"，
  // 所以单开这个标志。
  DWORD passThrough;
};

struct NysrfMsgHdr {
  DWORD magic;
  DWORD type;
  DWORD len; // payload 字节数
};
