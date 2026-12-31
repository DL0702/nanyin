#pragma once
#include <vector>
#include "common/ipc.h"
#include "server/theme.h"
#include <windows.h>
#include <string>
#include <d2d1.h>

// 从 exe 图标资源缓存的 logo 位图（设置窗顶部 Tab 旁画 logo 用）
ID2D1Bitmap* UiLogoCached(float want);
// 导出图标像素（预乘 BGRA，自上而下）。设置窗是 DC 渲染目标，WIC 路径恒 E_FAIL，
// 需要调用方用自己的 ID2D1RenderTarget::CreateBitmap 建位图。
bool UiLogoPixels(float want, std::vector<BYTE>* out, UINT* ow, UINT* oh);

bool UiInit(HINSTANCE hInst);
void UiShutdown();
void UiSetTheme(const wchar_t* path);
void UiSetVertical(bool v);
bool UiVertical();
void UiApply(const NysrfResp& r, const RECT& caret, bool haveCaret);
void UiHideCand();
void UiUpdateStatus();
void UiShowDemo(); // 换肤预览：弹出示例候选窗
// 本输入法是否被激活（用户切到 / 切走 nysrf）。状态窗只在激活期间显示。
void UiSetImeActive(bool on);
// 选中候选的高亮样式：tint(淡色底) / solid(实色底+反白字) / outline(描边) / underline(下划线)。
// 传空串表示"用主题文件里写的"。托盘菜单里手动选择，立即生效。
void UiSetSelectStyle(const std::wstring& style);
// 候选序号样式：arabic(1) / chinese(一) / circled(①) / roman(Ⅰ)。传空串 = 用主题里的。
// 托盘菜单「序号样式」里手动选择，候选窗与设置窗预览立即生效。
void UiSetNumberStyle(const std::wstring& style);
void UiShowMenuAt(HWND from);
// 当前生效的主题（设置窗口用同一套视觉语言绘制）
Theme UiCurrentTheme();

// 状态栏（浮动 中/半/。/≡ 小条）的属性设置：
//   hidden         隐藏状态栏 —— 完全不显示
//   docked         状态栏嵌入语言栏 —— 不随激活起落，常驻在任务栏语言栏区
//   hideFullscreen 全屏隐藏状态栏 —— 前台窗口全屏时临时收起
void UiSetStatusPrefs(bool hidden, bool docked, bool hideFullscreen);
// 显示输入法指示器：中英切换时在屏幕下方闪一下 中/A 提示（状态栏隐藏时也能感知档位）
void UiSetImeIndicator(bool on);
// 半角/全角：状态栏第二格的字样与可点性（切换本身走 NysrfSetFullWidth）
void UiSetFullWidthUi(bool fullWidth);
// 定时器驱动（~500ms 一次）：全屏状态等外部条件变化后重估状态栏可见性
void UiRefreshStatusVisibility();
