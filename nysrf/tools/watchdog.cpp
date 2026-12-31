// nysrf_watchdog.exe —— 常驻隐藏守护进程（登录时启动，随 nysrf 一起用）
//
// 为什么不用计划任务每分钟跑一次：
//   · powershell 计划任务会闪控制台；wscript 虽然静默，但仍然是定时任务；
//   · 搜狗这类输入法是常驻托盘/后台进程，不是定时任务。
// 本程序：WIN32 子系统（无控制台、无窗口），每 5 秒检查 nysrf_server.exe，
// 不在就拉起；自己用命名互斥保证单实例。以管理员权限随登录启动
// （计划任务 AtLogOn + Highest），所以能拉起带 UIAccess 清单的 server。
#include <windows.h>
#include <shellapi.h>
#include <tlhelp32.h>
#include <cwchar>
#include <string>
#include <cstdarg>
#include <cstdio>

namespace {

void WLog(const wchar_t* fmt, ...) {
  wchar_t buf[512];
  va_list ap;
  va_start(ap, fmt);
  _vsnwprintf_s(buf, _TRUNCATE, fmt, ap);
  va_end(ap);
  FILE* f = _wfopen(L"C:\\ProgramData\\nysrf\\watchdog.log", L"ab");
  if (f) {
    SYSTEMTIME st;
    GetLocalTime(&st);
    fwprintf(f, L"[%02u:%02u:%02u] %s\n", st.wHour, st.wMinute, st.wSecond, buf);
    fclose(f);
  }
}

// 服务端与看门狗同目录（安装位置可以是 D:\\nysrf 这类自定义目录），
// 不能用硬编码的 Program Files，否则自定义安装后 watchdog 找不到引擎。
static std::wstring ServerPath() {
  wchar_t self[MAX_PATH] = L"";
  GetModuleFileNameW(nullptr, self, MAX_PATH);
  std::wstring s = self;
  size_t p = s.find_last_of(L"\\/");
  if (p != std::wstring::npos) s = s.substr(0, p);
  return s + L"\\nysrf_server.exe";
}
const wchar_t* kMutexName = L"Local\\nysrf_watchdog_singleton";

bool IsServerRunning() {
  HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
  if (snap == INVALID_HANDLE_VALUE) return false;
  PROCESSENTRY32W pe{};
  pe.dwSize = sizeof(pe);
  bool found = false;
  if (Process32FirstW(snap, &pe)) {
    do {
      if (_wcsicmp(pe.szExeFile, L"nysrf_server.exe") == 0) {
        found = true;
        break;
      }
    } while (Process32NextW(snap, &pe));
  }
  CloseHandle(snap);
  return found;
}

void StartServer() {
  const std::wstring srv = ServerPath();
  if (GetFileAttributesW(srv.c_str()) == INVALID_FILE_ATTRIBUTES) {
    WLog(L"server exe missing: %s", srv.c_str());
    return;
  }
  // 必须走 ShellExecuteEx：server 清单带 uiAccess=true，CreateProcess 会 740
  // （即使调用者已提权），只有 shell/AppInfo 路径能授予 UIAccess 令牌。
  SHELLEXECUTEINFOW sei{};
  sei.cbSize = sizeof(sei);
  sei.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_FLAG_NO_UI;
  sei.lpVerb = L"open";
  sei.lpFile = srv.c_str();
  sei.nShow = SW_HIDE;
  SetLastError(0);
  if (ShellExecuteExW(&sei)) {
    WLog(L"started server (shell)");
    if (sei.hProcess) CloseHandle(sei.hProcess);
  } else {
    WLog(L"ShellExecuteEx failed err=%lu", GetLastError());
  }
}

// 登录时补写"每用户启用位"（HKCU）。缺了它 CTF 枚举得到档案却不激活，
// 新起的浏览器/程序就会"打不出中文"——实测重启后这个键会丢，必须每次登录补。
void EnsureEnableBits() {
  HKEY k = nullptr;
  const wchar_t* path =
      L"Software\\Microsoft\\CTF\\TIP\\{B205A6C1-3E7A-4F3B-9C2D-6A81E0F1A001}"
      L"\\LanguageProfile\\0x00000804\\{B205A6C1-3E7A-4F3B-9C2D-6A81E0F1A002}";
  if (RegCreateKeyExW(HKEY_CURRENT_USER, path, 0, nullptr, 0, KEY_SET_VALUE,
                      nullptr, &k, nullptr) == ERROR_SUCCESS) {
    DWORD one = 1;
    RegSetValueExW(k, L"Enable", 0, REG_DWORD, (const BYTE*)&one, sizeof(one));
    RegCloseKey(k);
    WLog(L"enable bit ensured");
  } else {
    WLog(L"enable bit write failed");
  }
}

// 登录时重启 ctfmon，让它按"刚写好的启用位"重新枚举输入法。
// 不重启的话，ctfmon 可能在启用位写进去之前就把"这份档案是禁用的"缓存下来了，
// 表现就是新起的浏览器里按键只到钩子、TSF 收不到（打不出中文）。
// 必须由 explorer 代启：watchdog 是提权进程，直接起 ctfmon 会变成高完整性进程。
void RestartCtfmon() {
  HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
  if (snap != INVALID_HANDLE_VALUE) {
    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    if (Process32FirstW(snap, &pe)) {
      do {
        if (_wcsicmp(pe.szExeFile, L"ctfmon.exe") == 0) {
          HANDLE p = OpenProcess(PROCESS_TERMINATE, FALSE, pe.th32ProcessID);
          if (p) {
            TerminateProcess(p, 0);
            CloseHandle(p);
          }
        }
      } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);
  }
  Sleep(600);
  ShellExecuteW(nullptr, L"open", L"explorer.exe",
                L"C:\\Windows\\System32\\ctfmon.exe", nullptr, SW_HIDE);
  WLog(L"ctfmon restarted");
}

}  // namespace

int WINAPI wWinMain(HINSTANCE, HINSTANCE, LPWSTR, int) {
  HANDLE mtx = CreateMutexW(nullptr, TRUE, kMutexName);
  if (mtx && GetLastError() == ERROR_ALREADY_EXISTS) {
    WLog(L"already running, exit");
    return 0;
  }
  WLog(L"watchdog start pid=%lu", GetCurrentProcessId());
  EnsureEnableBits();
  RestartCtfmon();

  int tick = 0;
  for (;;) {
    if (!IsServerRunning()) {
      WLog(L"server not running -> start");
      StartServer();
    } else if (++tick % 12 == 0) {
      WLog(L"server alive");
    }
    Sleep(5000);
  }
  return 0;
}
