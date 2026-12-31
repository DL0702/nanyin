#pragma once
#include <windows.h>
#include "common/ipc.h"

#define NYSRF_WM_STATE (WM_APP + 1) // main 窗口：lp = UiUpdate*（堆，UI 侧释放）
// main 窗口：wp = 1 本输入法被激活 / 0 全部取消激活（状态窗据此显示/隐藏）
// 注意别和 main.cpp 里的 NYSRF_WM_TRAY 撞车（那是 WM_APP+2）
#define NYSRF_WM_ACTIVE (WM_APP + 3)

struct UiUpdate {
  NysrfResp resp;
  RECT caret;
  bool haveCaret;
  // 【这条状态属于哪个前台窗口】候选窗是全局唯一的一个，但组合态是每个会话
  // （每个程序）一份。不带这个字段的话：A 程序组合到一半，用户切到 B 程序，
  // 那个 composing=1 的旧状态会一直让候选窗挂在屏幕上 —— 用户看到的就是
  // "没用输入法窗口还赖着"（2026-12-10 用户实测）。
  // UI 侧用 GetForegroundWindow() 与它比对，不一致就认为状态已过期，收起候选窗。
  HWND fgHwnd;
};

// 多客户端命名管道服务：每条连接一个工作线程，且**每条连接一个 Engine 会话**
// （组合态按连接隔离）；词库等共享数据用临界区串行化。UI 更新经 PostMessage 投递。
DWORD WINAPI NysrfPipeThread(LPVOID param);
void NysrfPipeStart();
void NysrfPipeStop();
void NysrfEngineLock();
void NysrfEngineUnlock();

// 状态窗点「中/A」：切换"最近活动会话"的中英模式。
// 多客户端下不存在全局唯一的中英态，所以只能作用于最近按键的那个会话。
void NysrfToggleActiveEnglish();

// 属性设置页用的状态查询/设置（注册表持久化 + 立即作用于共享数据/活动会话）：
bool NysrfQueryEnglish();          // 活动会话的中英态；没有活动会话时返回默认值
void NysrfSetEnglishDefault(bool en);  // 中文/英文：写默认值并同步活动会话
void NysrfSetTraditional(bool on);     // 简体/繁体
void NysrfSetFullWidth(bool on);       // 半角/全角（状态窗「半/全」格也走这里）
bool NysrfQueryFullWidth();

// Shift 独击的"按下兜底"（主窗口 60ms 定时器调用）：Chromium 类应用只送按下不送抬起，
// 按下 300ms 仍无组合键/抬起/后续按键解决，就当作独击切中/英。
void NysrfShiftTimerTick();
