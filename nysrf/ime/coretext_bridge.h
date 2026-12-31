#pragma once
#include <windows.h>
#include <string>

// 后备输入通道：给不激活 TSF TIP 的宿主（SearchApp 等）用。
// 由 dllmain 在 DLL_PROCESS_ATTACH 调用一次。
void NysrfBridgeStart(HINSTANCE hInst);

// 【关键】把候选窗的显示控制权开放给 TSF 服务。
// 开始菜单是 CoreWindow（沉浸式 shell），桌面进程的 TOPMOST 浮窗盖不过它；
// 但 nysrf.dll 同样加载在 SearchApp 进程里 —— 在本进程内创建的窗口与 CoreWindow
// 同处一个 z-band，就能显示出来（搜狗也是这么做的）。
// 参数：cands/n 候选列表，sel 选中下标，comp 组合串，x/y 屏幕坐标，
//       page/pages 当前页码（0 基）与总页数（用于显示「第 N/M 页」）。
void NysrfBridgeShowCand(const std::wstring* cands, int n, int sel,
                         const std::wstring& comp, int x, int y,
                         int page, int pages);
void NysrfBridgeHideCand();
