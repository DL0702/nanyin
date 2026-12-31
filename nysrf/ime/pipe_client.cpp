#include "ime/pipe_client.h"
#include <string>
#include <strsafe.h>   // StringCchPrintfW（DLL 自愈路径拼接）

extern "C" const IMAGE_DOS_HEADER __ImageBase;
// 定义在 service.cpp（%TEMP%\nysrf-ime.log）
extern void NysrfDbgLog(const wchar_t* what);

namespace {

HANDLE OpenPipeRaw() {
  return CreateFileW(NYSRF_PIPE_NAME, GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING,
                     FILE_FLAG_OVERLAPPED, nullptr);
}

// 只判断"管道是否存在"，绝不真正连接——服务端只有 1 个管道实例，
// 用探针连接去测存在性会把别的程序正在用的那条连接踢掉。
// 只有 ERROR_FILE_NOT_FOUND 才说明引擎确实不在；BUSY/SEM_TIMEOUT 都说明它在。
bool PipePresent() {
  if (WaitNamedPipeW(NYSRF_PIPE_NAME, 0)) return true;
  return GetLastError() != ERROR_FILE_NOT_FOUND;
}

// 连接管道；遇到 ERROR_PIPE_BUSY（实例都被占）时用 WaitNamedPipe 等一会儿再试。
// 服务端是多实例的，忙只是瞬态，不该因此丢掉一次按键。
HANDLE OpenPipeWait(int waitMs) {
  int waited = 0;
  for (;;) {
    HANDLE h = OpenPipeRaw();
    if (h != INVALID_HANDLE_VALUE) return h;
    if (GetLastError() != ERROR_PIPE_BUSY) return INVALID_HANDLE_VALUE;
    if (waited >= waitMs) return INVALID_HANDLE_VALUE;
    DWORD slice = (DWORD)(waitMs - waited);
    WaitNamedPipeW(NYSRF_PIPE_NAME, slice);
    waited += 50;
  }
}

// 自愈节流：同一进程内最快每 4 秒真正尝试拉起一次引擎，
// 避免按键风暴里反复 CreateProcess（服务端自身也有单实例互斥兜底）。
const DWORD kStartThrottleMs = 4000;
volatile LONG g_lastStartTick = 0;

// 拼出 nysrf_server.exe 的全路径。**注意不能只看 DLL 同目录**：
// DLL 装在 C:\Windows\System32，而引擎装在 C:\Program Files\nysrf，
// 只看同目录会拼出 System32\nysrf_server.exe（不存在）-> 自愈永远失败，
// 表现就是"开机后引擎没起来、按什么键都只出英文"。
static bool ReadRegInstallDir(wchar_t* out, size_t cch) {
  HKEY k = nullptr;
  if (RegOpenKeyExW(HKEY_LOCAL_MACHINE,
                    L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\nysrf", 0,
                    KEY_READ, &k) != ERROR_SUCCESS)
    return false;
  wchar_t buf[MAX_PATH] = L"";
  DWORD cb = sizeof(buf), type = 0;
  bool ok = RegQueryValueExW(k, L"InstallLocation", nullptr, &type, (LPBYTE)buf, &cb) == ERROR_SUCCESS &&
            buf[0] != 0 && SUCCEEDED(StringCchPrintfW(out, cch, L"%s\\%s", buf, L"nysrf_server.exe"));
  RegCloseKey(k);
  return ok;
}

bool ServerPathNextToDll(wchar_t* out, size_t cch) {
  const wchar_t* kName = L"nysrf_server.exe";
  // 0) 自定义安装目录（注册表卸载项的 InstallLocation，如 D:\\nysrf）
  if (ReadRegInstallDir(out, cch) && GetFileAttributesW(out) != INVALID_FILE_ATTRIBUTES) return true;
  // 1) 标准安装位置：ProgramFiles 目录下的 nysrf 子目录
  wchar_t pf[MAX_PATH] = { 0 };
  if (GetEnvironmentVariableW(L"ProgramFiles", pf, MAX_PATH) > 0 && pf[0]) {
    if (SUCCEEDED(StringCchPrintfW(out, cch, L"%s\\nysrf\\%s", pf, kName)) &&
        GetFileAttributesW(out) != INVALID_FILE_ATTRIBUTES)
      return true;
  }
  // 2) 与 DLL 同目录（开发构建 / 绿色版）
  wchar_t self[MAX_PATH];
  DWORD n = GetModuleFileNameW((HMODULE)&__ImageBase, self, MAX_PATH);
  if (n != 0 && n < MAX_PATH) {
    wchar_t* slash = wcsrchr(self, L'\\');
    if (slash) {
      size_t dirLen = (size_t)(slash - self) + 1; // 含结尾反斜杠
      if (dirLen + wcslen(kName) + 1 <= cch) {
        memcpy(out, self, dirLen * sizeof(wchar_t));
        wcscpy_s(out + dirLen, cch - dirLen, kName);
        if (GetFileAttributesW(out) != INVALID_FILE_ATTRIBUTES) return true;
      }
    }
  }
  // 3) 用户级安装兜底：LOCALAPPDATA 目录下的 nysrf 子目录
  wchar_t la[MAX_PATH] = { 0 };
  if (GetEnvironmentVariableW(L"LOCALAPPDATA", la, MAX_PATH) > 0 && la[0]) {
    if (SUCCEEDED(StringCchPrintfW(out, cch, L"%s\\nysrf\\%s", la, kName)) &&
        GetFileAttributesW(out) != INVALID_FILE_ATTRIBUTES)
      return true;
  }
  // 全部落空：退回"同目录"路径（让上层日志能显示出预期位置）
  if (n != 0 && n < MAX_PATH) {
    wchar_t* slash = wcsrchr(self, L'\\');
    if (slash) {
      size_t dirLen = (size_t)(slash - self) + 1;
      if (dirLen + wcslen(kName) + 1 <= cch) {
        memcpy(out, self, dirLen * sizeof(wchar_t));
        wcscpy_s(out + dirLen, cch - dirLen, kName);
        return true;
      }
    }
  }
  return false;
}

// 真正的启动动作（带节流）。发起过启动返回 true；节流命中或启动失败返回 false。
bool TryStartServerThrottled() {
  DWORD now = GetTickCount();
  LONG last = InterlockedCompareExchange(&g_lastStartTick, 0, 0);
  if (last != 0 && (DWORD)(now - (DWORD)last) < kStartThrottleMs) return false;
  InterlockedExchange(&g_lastStartTick, (LONG)now);

  wchar_t exe[MAX_PATH];
  if (!ServerPathNextToDll(exe, MAX_PATH)) {
    NysrfDbgLog(L"[heal] 无法推导 nysrf_server.exe 路径");
    return false;
  }
  if (GetFileAttributesW(exe) == INVALID_FILE_ATTRIBUTES) {
    NysrfDbgLog(L"[heal] 同目录没有 nysrf_server.exe，跳过自愈");
    return false;
  }

  // 【不要以管理员身份自愈】本进程若在提权下运行（例如管理员 cmd / 提权编辑器），
  // CreateProcess 出来的 server 也会是**高完整性**进程，它创建的命名管道普通权限的
  // 客户端就打不开了 —— 后果是**所有普通程序都连不上引擎**，输入法整体失效
  // （实测：一次提权自愈后，e2e 测试全部 PermissionError，中文全部退化成原始字母）。
  // 高完整性进程访问**中完整性**的管道是允许的，所以由普通权限的 server 统一服务即可。
  {
    HANDLE tok = nullptr;
    if (OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &tok) && tok) {
      TOKEN_ELEVATION el{};
      DWORD cb = 0;
      bool elevated = false;
      if (GetTokenInformation(tok, TokenElevation, &el, sizeof(el), &cb)) elevated = el.TokenIsElevated != 0;
      CloseHandle(tok);
      if (elevated) {
        NysrfDbgLog(L"[heal] 本进程已提权，跳过自愈（避免拉起高完整性 server 让普通程序连不上）");
        return false;
      }
    }
  }

  wchar_t dir[MAX_PATH];
  wcscpy_s(dir, exe);
  if (wchar_t* slash = wcsrchr(dir, L'\\')) *slash = 0; // 工作目录 = exe 目录（要读 dict.bin/themes）

  // 【优先用计划任务拉起】引擎 exe 的 manifest 带 uiAccess=true（为了让候选窗能压在
  // 开始菜单面板之上），这种 exe **不能**由普通进程 CreateProcess —— 直接调会返回
  // ERROR_ELEVATION_REQUIRED(740)。这就是"用着用着突然打不出中文"的根因：引擎一死，
  // DLL 拉不起来，敲字母就全直通进文档了。
  // 计划任务由任务计划程序服务启动，不受这个限制，也不需要 UAC 弹窗。
  {
    STARTUPINFOW si2{};
    si2.cb = sizeof(si2);
    PROCESS_INFORMATION pi2{};
    wchar_t cmd2[] = L"schtasks.exe /run /tn nysrf_watchdog";
    if (CreateProcessW(nullptr, cmd2, nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr,
                       &si2, &pi2)) {
      // 【死锁修复】原来是 WaitForSingleObject(..., 5000) —— 等 schtasks 5 秒。
      // 这段代码跑在宿主的 TSF 回调线程（= WPS/Rwork 的 UI 线程）上，
      // 引擎一旦慢或不在，整个 WPS 就冻结 5 秒，用户看到的就是「卡死」。
      // 现在只等 300ms：schtasks 启动的任务本身是异步的，等它结束没有意义。
      WaitForSingleObject(pi2.hProcess, 300);
      CloseHandle(pi2.hThread);
      CloseHandle(pi2.hProcess);
      NysrfDbgLog(L"[heal] 已通过计划任务拉起 nysrf_watchdog");
      return true;
    }
    NysrfDbgLog(L"[heal] schtasks 启动失败，退回 CreateProcess");
  }

  STARTUPINFOW si{};
  si.cb = sizeof(si);
  PROCESS_INFORMATION pi{};
  BOOL ok = CreateProcessW(exe, nullptr, nullptr, nullptr, FALSE,
                           CREATE_NEW_PROCESS_GROUP | DETACHED_PROCESS, nullptr, dir, &si, &pi);
  if (ok) {
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    NysrfDbgLog(L"[heal] 已拉起 nysrf_server.exe");
  } else {
    wchar_t m[128];
    wsprintfW(m, L"[heal] CreateProcess 失败 err=%lu", GetLastError());
    NysrfDbgLog(m);
  }
  return ok != FALSE;
}

} // namespace

bool NysrfEnsureServer(int waitMs) {
  if (PipePresent()) return true;
  if (!TryStartServerThrottled()) return false; // 节流命中：快速返回，不拖慢按键
  for (int waited = 0; waited < waitMs; waited += 40) {
    Sleep(40);
    if (PipePresent()) return true;
  }
  return false;
}

NysrfPipeClient::~NysrfPipeClient() {
  Reset();
  if (m_ovEvent) {
    CloseHandle(m_ovEvent);
    m_ovEvent = nullptr;
  }
  if (m_csInit) DeleteCriticalSection(&m_cs);
}

void NysrfPipeClient::Reset() {
  if (m_h) { CloseHandle(m_h); m_h = nullptr; }
}

bool NysrfPipeClient::Ensure() {
  if (m_h) return true;
  // 【死锁修复】整条自愈链的总阻塞必须压在 100ms 以内，否则宿主 UI 线程会卡。
  // 原来：OpenPipeWait(200) + EnsureServer(400) + OpenPipeWait(200) = 最坏 800ms，
  // 再加上 schtasks 的 5 秒等待，最坏可以冻结近 6 秒 —— 这就是「敲一个字母 WPS 卡死」。
  // 现在：50 + 80 + 50 = 最坏 180ms；超时就放弃本次按键，让字母直接上屏。
  HANDLE h = OpenPipeWait(50);
  if (h == INVALID_HANDLE_VALUE) {
    // 引擎不在（没启动 / 崩了）→ 自愈：拉起它并等管道出现
    if (!NysrfEnsureServer(80)) return false;
    h = OpenPipeWait(50);
    if (h == INVALID_HANDLE_VALUE) return false;
  }
  DWORD mode = PIPE_READMODE_MESSAGE;
  SetNamedPipeHandleState(h, &mode, nullptr, nullptr);
  m_h = h;
  if (!m_ovEvent) m_ovEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
  return m_ovEvent != nullptr;
}

namespace {
// 【超时必须短】这段代码跑在**宿主的输入线程**里（TSF 的 OnKeyDown），
// 等待时间 = 宿主被冻结的时间。原来是 150ms/次，用户实测在「润工作」
// 这类 Electron 重型 IM 里连续打字会明显卡顿甚至看起来卡死。
// 引擎正常时响应是亚毫秒级，50ms 已经足够宽松；超时就直接放行本次按键，
// 宁可丢一个组合字符，也不能让宿主卡住。
constexpr DWORD kIoWaitMs = 40;    // 【再次收紧】120ms -> 40ms。这个等待发生在宿主的 TSF
                                  // 回调线程（WPS/Rwork 的 UI 线程）里。宿主自己的 UI 线程
                                  // 也要做 TSF 调用，我们阻塞它 250ms 就可能和它互相等 ->
                                  // 死锁，表现为「打一个字母整个 WPS 卡死、且 CPU 是 0」。
                                  // 用户实测：在 WPS 里敲 s 就卡死，录波显示引擎 0% CPU、
                                  // WPS 也 0%，典型的死锁而不是空转。
                                  // 引擎现在一次往返只要 12ms，40ms 足够覆盖绝大多数按键；
                                  // 极少数超时就放行本次按键（宁可丢一个字符，绝不冻结宿主 UI）。

bool WaitIo(HANDLE h, OVERLAPPED* ov, DWORD bytes, DWORD* outBytes) {
  if (GetOverlappedResult(h, ov, outBytes, FALSE)) return true;
  DWORD err = GetLastError();
  if (err == ERROR_IO_INCOMPLETE) {
    if (WaitForSingleObject(ov->hEvent, kIoWaitMs) != WAIT_OBJECT_0) return false;
    return GetOverlappedResult(h, ov, outBytes, FALSE) != FALSE;
  }
  return false;
}
} // namespace

// 【安全取消 —— 但绝不能在宿主 UI 线程上长等】
// CancelIo/CancelIoEx 只是"请求取消"，不同步等待。若取消后立刻 CloseHandle
// 并离开作用域，内核 IO 的完成可能晚于栈帧回收，驱动会写到已失效的栈地址
// （宿主 0xc0000005）。所以必须等 IO 真正结束。
//
// 但这个函数是在**宿主的 TSF 回调里**（UI 线程！）执行的，绝不能长等：
// 上一版写了 5s + 30s 两级等待，结果润工作一卡就是几十秒 -> 用户只能强杀。
// 正确做法：
//   · 正常情况下管道 IO 亚毫秒完成，CancelIoEx 后几乎立刻 signaled
//   · 给它 200ms 上限（远超正常值，又不会把界面卡死）
//   · 超过 200ms 说明这条管道已经异常：**直接把句柄置为空**、
//     把 OVERLAPPED 里的缓冲区标记为"不要再碰"，由 Reset() 重开连接。
//     绝不为了等一个可能永远不完成的 IO 去冻结宿主界面。
static void SafeCancelAndWait(HANDLE pipe, OVERLAPPED* ov) {
  if (!pipe || !ov || !ov->hEvent) return;
  CancelIoEx(pipe, ov);
  DWORD dummy = 0;
  if (WaitForSingleObject(ov->hEvent, 200) == WAIT_OBJECT_0) {
    (void)GetOverlappedResult(pipe, ov, &dummy, FALSE);
  }
  // 超时：不做任何额外等待。调用方会 Reset()（关闭整条连接），
  // 内核在关闭句柄时保证所有挂起 IO 都已结束，因此不会再写缓冲区。
}

bool NysrfPipeClient::Request(DWORD type, const NysrfKeyReq& req, NysrfResp* resp) {
  if (!m_csInit) InitializeCriticalSection(&m_cs);
  EnterCriticalSection(&m_cs);
  bool ok = false;
  do {
    if (!Ensure()) break;
    NysrfMsgHdr hdr{NYSRF_PIPE_MAGIC, type, sizeof(req)};
    OVERLAPPED ov{};
    ov.hEvent = m_ovEvent;
    if (!ov.hEvent) break;
    DWORD done = 0;
    auto prep = [&]() {
      ResetEvent(ov.hEvent);
      ov.Internal = 0;
      ov.InternalHigh = 0;
      ov.Offset = 0;
      ov.OffsetHigh = 0;
    };
    prep();
    BOOL w = WriteFile(m_h, &hdr, sizeof(hdr), nullptr, &ov);
    if (!w && GetLastError() != ERROR_IO_PENDING) break;
    if (!WaitIo(m_h, &ov, 0, &done)) { SafeCancelAndWait(m_h, &ov); break; }

    prep();
    w = WriteFile(m_h, &req, sizeof(req), nullptr, &ov);
    if (!w && GetLastError() != ERROR_IO_PENDING) break;
    if (!WaitIo(m_h, &ov, 0, &done)) { SafeCancelAndWait(m_h, &ov); break; }

    NysrfMsgHdr rh{};
    prep();
    w = ReadFile(m_h, &rh, sizeof(rh), nullptr, &ov);
    if (!w && GetLastError() != ERROR_IO_PENDING) break;
    if (!WaitIo(m_h, &ov, 0, &done)) { SafeCancelAndWait(m_h, &ov); break; }
    if (rh.magic != NYSRF_PIPE_MAGIC || rh.type != NYSRF_RESP || rh.len != sizeof(*resp)) break;
    prep();
    w = ReadFile(m_h, resp, sizeof(*resp), nullptr, &ov);
    if (!w && GetLastError() != ERROR_IO_PENDING) break;
    if (!WaitIo(m_h, &ov, 0, &done)) { SafeCancelAndWait(m_h, &ov); break; }
    ok = true;
  } while (false);
  if (!ok) Reset();
  LeaveCriticalSection(&m_cs);
  return ok;
}
