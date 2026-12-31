// ime_imm32.cpp — 传统 IMM32 输入法（给 UWP / CoreText 宿主用：开始菜单搜索、设置等）
//
// 背景：Windows.UI.Text.Core 的宿主（Start 搜索、设置、部分 UWP 应用）**不走桌面 TSF TIP**，
// 只认 IMM32 输入法。搜狗/QQ 能在这类界面输入，是因为它们同时提供 TSF TIP + 传统 IME。
// 这里补上传统 IME 这一半。
//
// 本文件是第 1 步：**最小可注册骨架** —— 全套 IMM32 导出都实现，但按键一律直通（返回 FALSE）。
// 目的是先把「注册 + 被系统加载」这条链路打通，确认 CTF/IMM32 能找到我们，
// 第 2 步再把 ImeProcessKey/ImeToAsciiEx 接到引擎管道。
//
// 注册方式（install.ps1 会做）：
//   HKLM\SYSTEM\CurrentControlSet\Control\Keyboard Layouts\<KLID>
//     "IME file" = "nysrf_imm32.ime"
//     "Layout Text" = "nysrf 拼音"
//     "Layout File" = "kbdus.dll"   （底层布局，IMM 需要）
//     "Layout Display Name" = "@C:\Windows\System32\nysrf.dll,-1001"（可选）
//
// 导出必须齐全，否则 IMM32 加载时会拒绝这个 IME。

#include <windows.h>
#include <imm.h>
#include <string>

#pragma comment(lib, "imm32.lib")

#define NYSRF_IME_EXPORT extern "C" __declspec(dllexport)

namespace {
HINSTANCE g_hInst = nullptr;
bool g_active = false;

// IMM32 里 IME 自己的「键盘布局号」。取一个自定义值，避免和系统 IME 冲突。
// 惯例是 0xE0xx 段（E001..E0FF 给第三方）。
const WORD kKlid = 0xE0F1;
} // namespace

BOOL WINAPI DllMain(HINSTANCE hInst, DWORD reason, LPVOID) {
  if (reason == DLL_PROCESS_ATTACH) {
    g_hInst = hInst;
    DisableThreadLibraryCalls(hInst);
  }
  return TRUE;
}

// ---------- 必需导出 ----------

// 系统询问这个 IME 的能力。返回 IMEINFO。
NYSRF_IME_EXPORT BOOL WINAPI ImeInquire(LPIMEINFO lpIMEInfo, LPWSTR lpszUIClass,
                                        LPWSTR lpszDataFile) {
  if (!lpIMEInfo) return FALSE;
  ZeroMemory(lpIMEInfo, sizeof(*lpIMEInfo));
  lpIMEInfo->dwPrivateDataSize = 0;
  // 这些标志决定系统怎么调用我们：
  //   IME_CMODE_NATIVE  首键是「切换输入模式」的键（我们不用）
  //   IME_CMODE_ALPHANUMERIC  默认英文模式
  lpIMEInfo->fdwProperty = IME_PROP_KBD_CHAR_FIRST | IME_PROP_IGNORE_UPKEYS |
                           IME_PROP_END_UNLOAD | IME_PROP_UNICODE;
  lpIMEInfo->fdwConversionCaps = IME_CMODE_NATIVE | IME_CMODE_ALPHANUMERIC;
  lpIMEInfo->fdwSentenceCaps = IME_SMODE_NONE;
  lpIMEInfo->fdwUICaps = UI_CAP_2700;
  lpIMEInfo->fdwSCSCaps = 0;
  lpIMEInfo->fdwSelectCaps = SELECT_CAP_CONVERSION;

  if (lpszUIClass) lstrcpyW(lpszUIClass, L"nysrf_imm32_ui");
  if (lpszDataFile) lpszDataFile[0] = L'\0';
  (void)kKlid;
  return TRUE;
}

// 用户点「属性」时调用。我们没有独立配置窗口，直接返回 FALSE（由系统灰掉菜单项）。
NYSRF_IME_EXPORT BOOL WINAPI ImeConfigure(HKL hKL, HWND hWnd, DWORD dwMode, LPVOID lpData) {
  (void)hKL; (void)hWnd; (void)dwMode; (void)lpData;
  return FALSE;
}

NYSRF_IME_EXPORT BOOL WINAPI ImeDestroy(UINT uReserved) {
  (void)uReserved;
  return TRUE;
}

NYSRF_IME_EXPORT LRESULT WINAPI ImeEscape(HIMC hIMC, UINT uSubFunc, LPVOID lpData) {
  (void)hIMC; (void)uSubFunc; (void)lpData;
  return 0;
}

// 决定某个键要不要交给 IME 处理。第 1 步：全部直通（FALSE）。
// 第 2 步会改：字母键返回 TRUE，并把键送去引擎。
NYSRF_IME_EXPORT BOOL WINAPI ImeProcessKey(HIMC hIMC, UINT vKey, LPARAM lKeyData,
                                           CONST LPBYTE lpbKeyState) {
  (void)hIMC; (void)vKey; (void)lKeyData; (void)lpbKeyState;
  return FALSE;
}

NYSRF_IME_EXPORT BOOL WINAPI ImeSelect(HIMC hIMC, BOOL fSelect) {
  (void)hIMC;
  g_active = fSelect != FALSE;
  return TRUE;
}

NYSRF_IME_EXPORT BOOL WINAPI ImeSetActiveContext(HIMC hIMC, BOOL fFlag) {
  (void)hIMC; (void)fFlag;
  return TRUE;
}

// 把按键翻译成输出。第 1 步不产出任何东西（返回 0）。
NYSRF_IME_EXPORT UINT WINAPI ImeToAsciiEx(UINT uVKey, UINT uScanCode, CONST LPBYTE lpbKeyState,
                                          LPTRANSMSGLIST lpTransBuf, UINT fuState, HIMC hIMC) {
  (void)uVKey; (void)uScanCode; (void)lpbKeyState; (void)lpTransBuf; (void)fuState; (void)hIMC;
  return 0;
}

// 系统通知（焦点变化、模式切换等）
NYSRF_IME_EXPORT BOOL WINAPI NotifyIME(HIMC hIMC, DWORD dwAction, DWORD dwIndex, DWORD dwValue) {
  (void)hIMC; (void)dwAction; (void)dwIndex; (void)dwValue;
  return TRUE;
}

// ---------- 可选导出（系统会探测，缺了也能跑，但补齐更稳）----------

NYSRF_IME_EXPORT BOOL WINAPI ImeRegisterWord(LPCWSTR lpszReading, DWORD dwStyle,
                                             LPCWSTR lpszRegister) {
  (void)lpszReading; (void)dwStyle; (void)lpszRegister;
  return FALSE;
}

NYSRF_IME_EXPORT BOOL WINAPI ImeUnregisterWord(LPCWSTR lpszReading, DWORD dwStyle,
                                               LPCWSTR lpszUnregister) {
  (void)lpszReading; (void)dwStyle; (void)lpszUnregister;
  return FALSE;
}

NYSRF_IME_EXPORT UINT WINAPI ImeGetRegisterWordStyle(UINT nItem, LPSTYLEBUFW lpStyleBuf) {
  (void)nItem; (void)lpStyleBuf;
  return 0;
}

NYSRF_IME_EXPORT UINT WINAPI ImeEnumRegisterWord(REGISTERWORDENUMPROCW lpfnEnumProc,
                                                 LPCWSTR lpszReading, DWORD dwStyle,
                                                 LPVOID lpData) {
  (void)lpfnEnumProc; (void)lpszReading; (void)dwStyle; (void)lpData;
  return 0;
}

NYSRF_IME_EXPORT BOOL WINAPI ImeSetCompositionString(HIMC hIMC, DWORD dwIndex, LPVOID lpComp,
                                                     DWORD dwCompLen, LPVOID lpRead,
                                                     DWORD dwReadLen) {
  (void)hIMC; (void)dwIndex; (void)lpComp; (void)dwCompLen; (void)lpRead; (void)dwReadLen;
  return FALSE;
}

// 供 install.ps1 / 自检用：把 KLID 暴露出来
NYSRF_IME_EXPORT WORD WINAPI NysrfImeKlid(void) { return kKlid; }
