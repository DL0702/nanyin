// nysrf.ime — IMM32 真通道（M2-B）。
// 为什么：conhost（cmd/PowerShell 的控制台宿主）原生走 IMM32 协议；纯 TSF TIP 经 CUAS
// 桥接进控制台时有系统级的"组合首键穿透"（实测微软拼音同样中招：敲 ipconfig 出
// iipconfig）。真 IMM32 IME 直接接管控制台输入，从根上绕开 CUAS。
//
// 收键：ImeProcessKey 同步问 nysrf_server（命名管道，协议同 common/ipc.h），
// 缓存回复；ImeToAsciiEx 用缓存回复生成 TRANSMSG：
//   组合开始  WM_IME_STARTCOMPOSITION
//   组合更新  WM_IME_COMPOSITION (GCS_COMPSTR)，组合串写在 HIMC 的 CompStr
//   提交      WM_IME_COMPOSITION (GCS_RESULTSTR) + WM_IME_ENDCOMPOSITION
//            （组合未开时的短提交，如中文标点：直接 WM_IME_CHAR 逐字）
// 候选窗仍由 nysrf_server 的 D2D 窗口绘制（server 收到按键会推 UI 状态）。
// 限制：Shift 独击切中英在 IMM32 通道收不到（无独立 Shift 事件），用托盘菜单切。
#include <windows.h>
#include <immdev.h>
#include "common/ipc.h"

// ---------------- 调试日志（%TEMP%\nysrf-ime64.log，UTF-8） ----------------
static void ImeLog(const char* what) {
  char path[MAX_PATH];
  UINT n = GetTempPathA(MAX_PATH, path);
  if (n == 0 || n >= MAX_PATH - 20) return;
  lstrcatA(path, "nysrf-ime64.log");
  HANDLE f = CreateFileA(path, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                         OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (f == INVALID_HANDLE_VALUE) return;
  SYSTEMTIME st;
  GetLocalTime(&st);
  char line[512];
  int len = wsprintfA(line, "[%02d:%02d:%02d.%03d] %s\r\n", st.wHour, st.wMinute, st.wSecond,
                      st.wMilliseconds, what);
  DWORD done = 0;
  WriteFile(f, line, (DWORD)len, &done, nullptr);
  CloseHandle(f);
}

static void ImeLogKey(const char* tag, UINT vk, const NysrfResp& r) {
  char b[160];
  wsprintfA(b, "%s vk=%02X eat=%d comp=%d commit=%d eng=%d", tag, vk, r.eat, r.composing,
            r.commit[0] ? 1 : 0, r.english);
  ImeLog(b);
}

// ---------------- 管道客户端（自足，单连接复用） ----------------
namespace {

CRITICAL_SECTION g_cs;
bool g_csInit = false;
HANDLE g_pipe = nullptr;

bool WriteAll(HANDLE h, const void* buf, DWORD len) {
  DWORD done = 0;
  return WriteFile(h, buf, len, &done, nullptr) && done == len;
}
bool ReadAll(HANDLE h, void* buf, DWORD len) {
  DWORD done = 0;
  return ReadFile(h, buf, len, &done, nullptr) && done == len;
}

HANDLE OpenPipe() {
  return CreateFileW(NYSRF_PIPE_NAME, GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0,
                     nullptr);
}

// 失败时关掉重连一次；仍失败返回 false（server 不在 → 按键直通）
bool PipeRequest(DWORD type, const NysrfKeyReq& req, NysrfResp* resp) {
  if (!g_csInit) {
    InitializeCriticalSection(&g_cs);
    g_csInit = true;
  }
  EnterCriticalSection(&g_cs);
  bool ok = false;
  for (int attempt = 0; attempt < 2 && !ok; ++attempt) {
    if (!g_pipe) g_pipe = OpenPipe();
    if (g_pipe == INVALID_HANDLE_VALUE || !g_pipe) {
      g_pipe = nullptr;
      break;
    }
    NysrfMsgHdr hdr{NYSRF_PIPE_MAGIC, type, sizeof(req)};
    NysrfMsgHdr rh{};
    if (WriteAll(g_pipe, &hdr, sizeof(hdr)) && WriteAll(g_pipe, &req, sizeof(req)) &&
        ReadAll(g_pipe, &rh, sizeof(rh)) && rh.magic == NYSRF_PIPE_MAGIC &&
        rh.type == NYSRF_RESP && rh.len == sizeof(*resp) &&
        ReadAll(g_pipe, resp, sizeof(*resp)))
      ok = true;
    if (!ok) {
      CloseHandle(g_pipe);
      g_pipe = nullptr;
    }
  }
  LeaveCriticalSection(&g_cs);
  return ok;
}

void PipeCancel() {
  NysrfKeyReq req{};
  NysrfResp resp{};
  PipeRequest(NYSRF_REQ_CANCEL, req, &resp);
}

// ---------------- 组合/提交状态 ----------------
HIMC g_himc = nullptr;   // 当前活动的输入上下文（SetContext TRUE 时记下）
bool g_compOpen = false; // 本进程内已发出 START、尚未 END
NysrfResp g_resp;        // ImeProcessKey 的缓存回复（ToAsciiEx 用）
bool g_haveResp = false;

// 把组合串/结果串写进 HIMC 的 COMPOSITIONSTRING（Unicode：长度按 WCHAR 计）
bool SetCompStrings(HIMC hIMC, const wchar_t* comp, const wchar_t* result) {
  LPINPUTCONTEXT ctx = ImmLockIMC(hIMC);
  if (!ctx) return false;
  bool ok = false;
  const int compLen = comp ? lstrlenW(comp) : 0;
  const int resLen = result ? lstrlenW(result) : 0;
  const DWORD compBytes = (DWORD)compLen * sizeof(wchar_t);
  const DWORD resBytes = (DWORD)resLen * sizeof(wchar_t);
  const DWORD need = sizeof(COMPOSITIONSTRING) + compBytes + resBytes + sizeof(wchar_t) * 2;
  if (ctx->hCompStr) {
    HIMCC nc = ImmReSizeIMCC(ctx->hCompStr, need);
    if (nc) ctx->hCompStr = nc;
  }
  LPCOMPOSITIONSTRING cs = (LPCOMPOSITIONSTRING)ImmLockIMCC(ctx->hCompStr);
  if (cs) {
    if (ImmGetIMCCLockCount(ctx->hCompStr) == 1) {
      ZeroMemory(cs, sizeof(COMPOSITIONSTRING));
      cs->dwSize = need;
      cs->dwCompStrOffset = sizeof(COMPOSITIONSTRING);
      cs->dwCompStrLen = (DWORD)compLen;
      if (compLen) memcpy((BYTE*)cs + cs->dwCompStrOffset, comp, compBytes);
      cs->dwResultStrOffset = sizeof(COMPOSITIONSTRING) + compBytes;
      cs->dwResultStrLen = (DWORD)resLen;
      if (resLen) memcpy((BYTE*)cs + cs->dwResultStrOffset, result, resBytes);
      cs->dwCursorPos = (DWORD)compLen; // 光标在组合串尾
      ok = true;
    }
    ImmUnlockIMCC(ctx->hCompStr);
  }
  ImmUnlockIMC(hIMC);
  return ok;
}

} // namespace

// ---------------- 消息生成 ----------------
namespace {

// 往 lpTransBuf 追加一条消息；返回写入条数
UINT PutMsg(LPTRANSMSG buf, UINT idx, UINT msg, WPARAM wp, LPARAM lp) {
  buf[idx].message = msg;
  buf[idx].wParam = wp;
  buf[idx].lParam = lp;
  return idx + 1;
}

} // namespace

// ---------------- 导出函数 ----------------
static const wchar_t kUiClassName[] = L"nysrf.ime.ui";

LRESULT CALLBACK UiWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
  return DefWindowProcW(hwnd, msg, wp, lp);
}

BOOL WINAPI DllMain(HMODULE, DWORD reason, LPVOID) {
  // 排查用标记。DllMain 是 DLL 被装载时的第一个入口，比 ImeInquire 更早 ——
  // 用它区分两种情况：① 系统在装载 IMM32 布局时**根本没加载我们的 DLL**；
  // ② 加载了，但我们的 ImeInquire 从未被调用（说明卡在加载之后的校验里）。
  // 之前只靠 ImeInquire 里的日志，这两种情况看起来一样（都没有日志）。
  if (reason == DLL_PROCESS_ATTACH) ImeLog("dll attach");
  else if (reason == DLL_PROCESS_DETACH) ImeLog("dll detach");
  return TRUE;
}

BOOL WINAPI ImeInquire(LPIMEINFO lpIMEInfo, LPWSTR lpszUIClass, DWORD /*dwSystemInfoFlags*/) {
  ImeLog("ime inquire");
  if (!lpIMEInfo) return FALSE;
  ZeroMemory(lpIMEInfo, sizeof(IMEINFO));
  lpIMEInfo->dwPrivateDataSize = 0;
  // 参照样本：本机装着搜狗拼音，它同时有 IMM32 版（SogouPY.ime）与 TSF 版，且 IMM32 版
  // **能在这台机器上正常加载**（实测 LoadKeyboardLayout('E00D0804') 返回有效 HKL
  // 0xE00D0804，并出现在系统键盘列表里）。它的 IMEINFO 是：
  //     fdwProperty = 0x001E0002（含 IME_PROP_SPECIAL_UI）、UIClass = 'SoPY_UI'
  // 也就是说 SPECIAL_UI 不但不是问题，反而是正规 IMM32 输入法的常规形态。
  // 之前两次失败其实是**缺 VERSIONINFO 资源**（ImmInstallIME 报 1813
  // ERROR_RESOURCE_TYPE_NOT_FOUND），而不是这些标志；中间把 SPECIAL_UI 去掉属于误判，
  // 现在恢复成与搜狗一致的形态（带 UI 类 + 注册窗口类），版本资源已另行补上。
  lpIMEInfo->fdwProperty =
      IME_PROP_UNICODE | IME_PROP_IGNORE_UPKEYS | IME_PROP_AT_CARET | IME_PROP_SPECIAL_UI;
  lpIMEInfo->fdwConversionCaps = IME_CMODE_NATIVE | IME_CMODE_ALPHANUMERIC;
  lpIMEInfo->fdwSentenceCaps = 0;
  lpIMEInfo->fdwUICaps = UI_CAP_2700;
  lpIMEInfo->fdwSCSCaps = 0;
  lpIMEInfo->fdwSelectCaps = SELECT_CAP_CONVERSION;
  WNDCLASSEXW wc = {};
  wc.cbSize = sizeof(wc);
  wc.lpfnWndProc = UiWndProc;
  wc.hInstance = GetModuleHandleW(nullptr);
  wc.lpszClassName = kUiClassName;
  RegisterClassExW(&wc);
  if (lpszUIClass) lstrcpyW(lpszUIClass, kUiClassName);
  return TRUE;
}

BOOL WINAPI ImeSelect(HIMC hIMC, BOOL fSelect) {
  if (fSelect && hIMC) {
    // 默认进入中文原生模式：字母才会走 ImeProcessKey（否则 imm32 直接出英文字母）
    LPINPUTCONTEXT ctx = ImmLockIMC(hIMC);
    if (ctx) {
      ctx->fdwConversion = IME_CMODE_NATIVE;
      ImmUnlockIMC(hIMC);
    }
  } else if (!fSelect) {
    PipeCancel();
    g_compOpen = false;
    g_haveResp = false;
  }
  return TRUE;
}

// 应用焦点进出：退出时复位引擎组合态（会话在 server 侧按连接隔离）
BOOL WINAPI ImeSetContext(HIMC hIMC, BOOL fFlag) {
  if (fFlag) {
    g_himc = hIMC;
    if (hIMC) {
      // 一律置为中文原生模式。首次激活要默认中文；已存在的上下文也要强制归位 ——
      // 应用（或系统记住的上次状态）可能把 fdwConversion 弄成英文，
      // 那样字母就不走 ImeProcessKey 了，输入法等于失效。
      LPINPUTCONTEXT ctx = ImmLockIMC(hIMC);
      if (ctx) {
        ctx->fdwConversion = IME_CMODE_NATIVE;
        ImmUnlockIMC(hIMC);
      }
    }
  } else {
    if (g_compOpen) {
      PipeCancel();
      g_compOpen = false;
    }
    g_haveResp = false;
    g_himc = nullptr;
  }
  return TRUE;
}

BOOL WINAPI ImeSetActiveContext(HIMC hIMC, BOOL fFlag) {
  return ImeSetContext(hIMC, fFlag);
}

// IMM32 的门槛问询： TRUE=本 IME 处理这个键（随后 ToAsciiEx 会拿到它）
BOOL WINAPI ImeProcessKey(HIMC hIMC, UINT uVKey, LPARAM lParam, CONST LPBYTE lpbKeyState) {
  if (!g_himc || !lpbKeyState) return FALSE;
  UINT vk = uVKey & 0xFF;
  NysrfKeyReq req{};
  req.vkey = (BYTE)vk;
  req.scan = (BYTE)((lParam >> 16) & 0xFF);
  req.down = 1;
  req.shift = (lpbKeyState[VK_SHIFT] & 0x80) != 0;
  req.ctrl = (lpbKeyState[VK_CONTROL] & 0x80) != 0;
  req.alt = (lpbKeyState[VK_MENU] & 0x80) != 0;
  NysrfResp resp{};
  if (!PipeRequest(NYSRF_REQ_KEY, req, &resp)) return FALSE; // server 不在：直通
  g_resp = resp;
  g_haveResp = true;
  ImeLogKey("ime process", vk, resp);
  return resp.eat ? TRUE : FALSE;
}

// 键真正被处理：用 ProcessKey 缓存的回复生成 TRANSMSG
UINT WINAPI ImeToAsciiEx(UINT uVKey, UINT /*uScanCode*/, CONST LPBYTE /*lpbKeyState*/,
                         LPTRANSMSGLIST lpdwTransBuf, UINT /*uState*/, HIMC hIMC) {
  if (!g_haveResp) return 0;
  NysrfResp resp = g_resp;
  g_haveResp = false;
  UINT vk = uVKey & 0xFF;
  ImeLogKey("ime toascii", vk, resp);

  LPTRANSMSG m = (LPTRANSMSG)lpdwTransBuf;
  UINT n = 0;
  const bool wasOpen = g_compOpen;

  if (resp.commit[0]) {
    // 提交：结果串写进 HIMC。组合开着走标准 GCS_RESULTSTR+END；
    // 没开过组合（未组合时的中文标点）直接逐字 WM_IME_CHAR，conhost 原生支持。
    if (wasOpen) {
      SetCompStrings(hIMC, L"", resp.commit);
      n = PutMsg(m, n, WM_IME_COMPOSITION, 0, GCS_RESULTSTR);
      n = PutMsg(m, n, WM_IME_ENDCOMPOSITION, 0, 0);
      g_compOpen = false;
    } else {
      for (const wchar_t* p = resp.commit; *p && n < 12; ++p)
        n = PutMsg(m, n, WM_IME_CHAR, (WPARAM)*p, 1L);
    }
  } else if (resp.composing) {
    // 组合中：确保 START 已发，然后刷新组合串
    if (!wasOpen) n = PutMsg(m, n, WM_IME_STARTCOMPOSITION, 0, 0);
    SetCompStrings(hIMC, resp.comp, L"");
    n = PutMsg(m, n, WM_IME_COMPOSITION, 0, GCS_COMPSTR);
    g_compOpen = true;
  } else if (wasOpen) {
    // 组合被取消（Esc 等）：收尾
    SetCompStrings(hIMC, L"", L"");
    n = PutMsg(m, n, WM_IME_ENDCOMPOSITION, 0, 0);
    g_compOpen = false;
  }
  return n;
}

BOOL WINAPI ImeDestroy(UINT) { return TRUE; }
BOOL WINAPI ImeConfigure(HKL, HWND, DWORD, LPVOID) { return TRUE; }

// 应用请求取消组合（CPS_CANCEL）等：复位引擎并收尾组合
BOOL WINAPI NotifyIME(HIMC hIMC, DWORD dwAction, DWORD dwIndex, DWORD dwValue) {
  if (dwAction == NI_COMPOSITIONSTR && dwIndex == CPS_CANCEL && g_compOpen && hIMC) {
    PipeCancel();
    SetCompStrings(hIMC, L"", L"");
    // 无 TRANSMSG 通道：直接生成消息
    LPINPUTCONTEXT ctx = ImmLockIMC(hIMC);
    if (ctx) {
      HIMCC hb = ImmReSizeIMCC(ctx->hMsgBuf, sizeof(TRANSMSG) * 2);
      if (hb) {
        ctx->hMsgBuf = hb;
        LPTRANSMSG mb = (LPTRANSMSG)ImmLockIMCC(hb);
        if (mb) {
          mb[0].message = WM_IME_COMPOSITION;
          mb[0].wParam = 0;
          mb[0].lParam = GCS_COMPSTR;
          mb[1].message = WM_IME_ENDCOMPOSITION;
          mb[1].wParam = 0;
          mb[1].lParam = 0;
          ImmUnlockIMCC(hb);
          ctx->dwNumMsgBuf = 2;
          ImmGenerateMessage(hIMC);
          g_compOpen = false;
        }
      }
      ImmUnlockIMC(hIMC);
    }
  }
  return TRUE;
}

BOOL WINAPI ImeSetCompositionString(HIMC, DWORD, LPVOID, DWORD, LPVOID, DWORD) { return FALSE; }
DWORD WINAPI ImeConversionList(HIMC, LPCTSTR, LPCANDIDATELIST, DWORD, UINT) { return 0; }
LRESULT WINAPI ImeEscape(HIMC, UINT, LPVOID) { return 0; }
BOOL WINAPI ImeRegisterWord(LPWSTR, DWORD, LPWSTR) { return TRUE; }
BOOL WINAPI ImeUnregisterWord(LPWSTR, DWORD, LPWSTR) { return TRUE; }
UINT WINAPI ImeGetRegisterWordStyle(UINT, LPSTYLEBUF) { return 0; }
UINT WINAPI ImeEnumRegisterWord(REGISTERWORDENUMPROC, LPCTSTR, DWORD, LPCTSTR, LPVOID) { return 0; }
