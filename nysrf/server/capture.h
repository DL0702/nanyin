#pragma once
#include <windows.h>

// 截图功能：全局快捷键 → 冻结全屏快照遮罩 → 拖拽框选区域 → 复制到剪贴板，
// 可选同时保存 PNG 到「图片\nysrf截图」。
// 配置存 HKCU\Software\nysrf：Screenshot(开关,默认1) / ShotHotkey(快捷键序号,默认0) /
// ShotSave(自动保存,默认1)。设置窗「属性设置」页可改，改动走 CaptureReload 即时生效。
// 独立线程跑遮罩窗口（消息自循环），不占主线程。

void CaptureStartup(HWND mainWnd); // 启动时读注册表并挂快捷键
void CaptureReload();              // 设置页改动后重挂快捷键
bool CaptureOnHotkey(WPARAM id);   // 主消息循环调用：是截图热键则起截屏线程并返回 true

const wchar_t* CaptureHotkeyLabel(int idx); // 设置页显示用（单一事实来源）
int CaptureHotkeyCount();
