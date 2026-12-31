#include <windows.h>
#include <shellapi.h>
#include <string>
#include <vector>
#include <algorithm>
#include "common/ipc.h"
#include "server/engine.h"
#include "server/candwindow.h"
#include "server/pipe_server.h"
#include "server/theme.h"
#include "server/settings.h"
#include "server/capture.h"
#include "server/update.h"

#define NYSRF_WM_TRAY (WM_APP + 2)
#define NYSRF_WM_STATE (WM_APP + 1) // 与 pipe_server.h 保持一致

// 词库/字频/用户词：整个进程一份，所有客户端会话共享（Engine::sh 指向它）
EngineShared g_engineShared;
HWND g_hMainUi = nullptr;

// 低级鼠标钩子：只记录"最近一次鼠标按键/滚轮"的时间，供 Shift 独击判断排除
// "Shift+鼠标选择"——框选/点选文件、Shift+滚轮时没有字母按键，键盘侧分辨不了，
// 以前会被当成单击 Shift 而误切英文（用户反馈"没按 Shift 却变英文"）。
static HHOOK g_mouseHook = nullptr;
static LRESULT CALLBACK NysrfMouseHookProc(int code, WPARAM wParam, LPARAM lParam) {
  if (code == HC_ACTION) {
    switch (wParam) {
      case WM_LBUTTONDOWN:
      case WM_LBUTTONUP:
      case WM_RBUTTONDOWN:
      case WM_RBUTTONUP:
      case WM_MBUTTONDOWN:
      case WM_MBUTTONUP:
      case WM_MOUSEWHEEL:
      case WM_MOUSEHWHEEL:
        g_engineShared.lastMouseTick = GetTickCount();
        break;
      default:
        break;
    }
  }
  return CallNextHookEx(g_mouseHook, code, wParam, lParam);
}

static NOTIFYICONDATAW g_nid{};
std::wstring g_themeName = L"05-qingzhu";
// 选中候选的高亮样式（托盘菜单可选）。空串 = 沿用主题文件里 [candidate] selectStyle 的设置。
std::wstring g_selectStyle;
// 可选的四种高亮样式，下标与菜单命令 id 400..403 对应（设置窗口也用）
extern const wchar_t* const kSelectStyles[];
extern const wchar_t* const kSelectNames[];
const wchar_t* const kSelectStyles[] = {L"tint", L"solid", L"outline", L"underline"};
const wchar_t* const kSelectNames[] = {L"淡色底（默认）", L"实色底 + 反白字", L"描边",
                                       L"下划线"};

// ---- 配置 ----

static std::wstring ExeDir() {
  wchar_t path[MAX_PATH];
  GetModuleFileNameW(nullptr, path, MAX_PATH);
  std::wstring s = path;
  size_t p = s.find_last_of(L'\\');
  return p == std::wstring::npos ? L"." : s.substr(0, p);
}

// 【用户主题目录】%APPDATA%\nysrf\themes —— 与官方 themes\ 分开存放，
// 升级安装时官方目录会被 payload 覆盖，放这里才不会被冲掉。
// 同名时**用户主题优先**（方便覆盖官方主题的配色/贴图）。
static std::wstring UserThemeDir() {
  wchar_t ap[1024] = {0};
  if (GetEnvironmentVariableW(L"APPDATA", ap, 1024) > 0 && ap[0])
    return std::wstring(ap) + L"\\nysrf\\themes";
  return std::wstring();
}
static std::wstring UserThemePath(const std::wstring& base) {
  const std::wstring d = UserThemeDir();
  if (d.empty()) return std::wstring();
  const std::wstring p = d + L"\\" + base + L".theme";
  return (GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES) ? p : std::wstring();
}

static std::wstring ThemePath(const std::wstring& name) {
  const std::wstring up = UserThemePath(name);
  if (!up.empty()) return up; // 用户主题优先
  return ExeDir() + L"\\themes\\" + name + L".theme";
}

static std::wstring RegGetStr(const wchar_t* name, const wchar_t* def) {
  wchar_t buf[MAX_PATH];
  DWORD cb = sizeof(buf);
  if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\nysrf", name, RRF_RT_REG_SZ, nullptr, buf, &cb) ==
      ERROR_SUCCESS)
    return buf;
  return def;
}

static void RegSetStr(const wchar_t* name, const wchar_t* val) {
  HKEY hk;
  if (RegCreateKeyW(HKEY_CURRENT_USER, L"Software\\nysrf", &hk) == ERROR_SUCCESS) {
    RegSetValueExW(hk, name, 0, REG_SZ, (const BYTE*)val, (DWORD)(wcslen(val) + 1) * 2);
    RegCloseKey(hk);
  }
}

static DWORD RegGetDword(const wchar_t* name, DWORD def) {
  DWORD v = def, cb = sizeof(v);
  if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\nysrf", name, RRF_RT_REG_DWORD, nullptr, &v, &cb) !=
      ERROR_SUCCESS)
    return def;
  return v;
}

static void RegSetDword(const wchar_t* name, DWORD v) {
  HKEY hk;
  if (RegCreateKeyW(HKEY_CURRENT_USER, L"Software\\nysrf", &hk) == ERROR_SUCCESS) {
    RegSetValueExW(hk, name, 0, REG_DWORD, (const BYTE*)&v, sizeof(v));
    RegCloseKey(hk);
  }
}

// 英文联想开关（HKCU\Software\nysrf\EnSuggest，DWORD，默认关）。
// 关掉后英文模式恢复成"一律直通"，不再走联想组合 —— 觉得候选窗吵就关它。
static bool EnSuggestOn() { return RegGetDword(L"EnSuggest", 0) != 0; }

static bool AutostartOn() {
  wchar_t buf[MAX_PATH];
  DWORD cb = sizeof(buf);
  return RegGetValueW(HKEY_CURRENT_USER,
                      L"Software\\Microsoft\\Windows\\CurrentVersion\\Run", L"nysrf",
                      RRF_RT_REG_SZ, nullptr, buf, &cb) == ERROR_SUCCESS;
}

// B1b: 模糊音开关（注册表 Fuzzy，默认开）
static bool FuzzyOn() {
  DWORD v = 1, cb = sizeof(v);
  if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\nysrf", L"Fuzzy", RRF_RT_REG_DWORD,
                   nullptr, &v, &cb) == ERROR_SUCCESS)
    return v != 0;
  return true;
}

// 双拼开关（注册表 Shuangpin，默认关）
static bool ShuangpinOn() {
  DWORD v = 0, cb = sizeof(v);
  if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\nysrf", L"Shuangpin", RRF_RT_REG_DWORD,
                   nullptr, &v, &cb) == ERROR_SUCCESS)
    return v != 0;
  return false;
}

static void SetAutostart(bool on) {
  HKEY hk;
  if (RegCreateKeyW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Run", &hk) !=
      ERROR_SUCCESS)
    return;
  if (on) {
    wchar_t path[MAX_PATH];
    GetModuleFileNameW(nullptr, path, MAX_PATH);
    RegSetValueExW(hk, L"nysrf", 0, REG_SZ, (const BYTE*)path, (DWORD)(wcslen(path) + 1) * 2);
  } else {
    RegDeleteValueW(hk, L"nysrf");
  }
  RegCloseKey(hk);
}

// ---- 皮肤菜单 ----

std::vector<std::wstring> g_themeFiles;
std::vector<std::wstring> g_themeNames;

static void ScanThemes() {
  g_themeFiles.clear();
  g_themeNames.clear();
  // 先扫用户目录（%APPDATA%\nysrf\themes），再扫官方 themes\；同名以用户目录为准。
  auto scanOne = [&](const std::wstring& dir) {
    WIN32_FIND_DATAW fd;
    const std::wstring pat = dir + L"\\*.theme";
    HANDLE h = FindFirstFileW(pat.c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
      std::wstring file = fd.cFileName;
      if (file.size() <= 6) continue;
      std::wstring base = file.substr(0, file.size() - 6);
      bool dup = false;
      for (const auto& f : g_themeFiles)
        if (f == base) {
          dup = true;
          break;
        }
      if (dup) continue;
      Theme t;
      if (t.Load(dir + L"\\" + base + L".theme")) {
        g_themeFiles.push_back(base);
        g_themeNames.push_back(t.name.empty() ? base : t.name);
      }
    } while (FindNextFileW(h, &fd));
    FindClose(h);
  };
  const std::wstring ud = UserThemeDir();
  if (!ud.empty()) scanOne(ud);
  scanOne(ExeDir() + L"\\themes");
  // 文件名排序保证菜单顺序（01..10）
  std::vector<size_t> idx(g_themeFiles.size());
  for (size_t i = 0; i < idx.size(); ++i) idx[i] = i;
  std::sort(idx.begin(), idx.end(), [](size_t a, size_t b) { return g_themeFiles[a] < g_themeFiles[b]; });
  std::vector<std::wstring> f2, n2;
  for (auto i : idx) {
    f2.push_back(g_themeFiles[i]);
    n2.push_back(g_themeNames[i]);
  }
  g_themeFiles = f2;
  g_themeNames = n2;
}

static int CurThemeIndex() {
  for (size_t i = 0; i < g_themeFiles.size(); ++i)
    if (g_themeFiles[i] == g_themeName) return (int)i;
  return -1;
}

void UiShowMenuAt(HWND from) {
  HMENU m = CreatePopupMenu();
  AppendMenuW(m, MF_STRING, 500, L"设置(&O)...");
  AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
  HMENU skin = CreatePopupMenu();
  int cur = CurThemeIndex();
  for (size_t i = 0; i < g_themeFiles.size(); ++i)
    AppendMenuW(skin, MF_STRING | (i == (size_t)cur ? MF_CHECKED : 0), 100 + (int)i,
                g_themeNames[i].c_str());
  AppendMenuW(m, MF_POPUP, (UINT_PTR)skin, L"皮肤(&S)");
  HMENU lay = CreatePopupMenu();
  AppendMenuW(lay, MF_STRING | (UiVertical() ? MF_CHECKED : 0), 200, L"竖排");
  AppendMenuW(lay, MF_STRING | (!UiVertical() ? MF_CHECKED : 0), 201, L"横排");
  AppendMenuW(m, MF_POPUP, (UINT_PTR)lay, L"候选布局(&L)");
  AppendMenuW(m, MF_STRING | (AutostartOn() ? MF_CHECKED : 0), 300, L"开机自启(&R)");
  AppendMenuW(m, MF_STRING | (EnSuggestOn() ? MF_CHECKED : 0), 301, L"英文联想(&E)");
  AppendMenuW(m, MF_STRING | (FuzzyOn() ? MF_CHECKED : 0), 302, L"模糊音(&F)");
  HMENU sel = CreatePopupMenu();
  for (int i = 0; i < 4; ++i)
    AppendMenuW(sel, MF_STRING | (g_selectStyle == kSelectStyles[i] ? MF_CHECKED : 0), 400 + i,
                kSelectNames[i]);
  AppendMenuW(m, MF_POPUP, (UINT_PTR)sel, L"选中高亮(&H)");
  AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(m, MF_STRING, 303, L"检查更新(&U)");
  AppendMenuW(m, MF_STRING | (UpdateAutoOn() ? MF_CHECKED : 0), 304, L"自动检查更新(&A)");
  AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(m, MF_STRING, 999, L"退出(&X)");
  POINT pt;
  GetCursorPos(&pt);
  SetForegroundWindow(g_hMainUi);
  TrackPopupMenu(m, TPM_RIGHTBUTTON, pt.x, pt.y, 0, g_hMainUi, nullptr);
  PostMessageW(g_hMainUi, WM_NULL, 0, 0);
  DestroyMenu(m);
  UNREFERENCED_PARAMETER(from);
}

void ApplyThemeByName(const std::wstring& name) {
  g_themeName = name;
  RegSetStr(L"theme", name.c_str());
  // 同步写一份到 C:\ProgramData\nysrf\theme.txt：
  // 开始菜单的搜索框跑在 AppContainer 沙箱里读不到 HKCU，只能读文件，
  // bridge 靠这个文件决定用哪套主题（否则搜索框候选窗没有插画背景）。
  {
    wchar_t pd[MAX_PATH] = {0};
    if (GetEnvironmentVariableW(L"ProgramData", pd, MAX_PATH) > 0 && pd[0]) {
      std::wstring dir = std::wstring(pd) + L"\\nysrf";
      CreateDirectoryW(dir.c_str(), nullptr);
      std::wstring tf = dir + L"\\theme.txt";
      std::string utf8;
      int need = WideCharToMultiByte(CP_UTF8, 0, name.c_str(), -1, nullptr, 0, nullptr, nullptr);
      if (need > 0) {
        utf8.resize((size_t)need);
        WideCharToMultiByte(CP_UTF8, 0, name.c_str(), -1, &utf8[0], need, nullptr, nullptr);
        if (!utf8.empty() && utf8.back() == 0) utf8.pop_back();
      }
      FILE* f = _wfopen(tf.c_str(), L"wb");
      if (f) { fwrite(utf8.data(), 1, utf8.size(), f); fclose(f); }
    }
  }
  UiSetTheme(ThemePath(name).c_str());
  // 主题文件里也写了 selectStyle，但用户手动选过的优先，别被主题覆盖掉
  if (!g_selectStyle.empty()) UiSetSelectStyle(g_selectStyle);
  // 序号样式：托盘菜单手动选过就以注册表为准（主题文件里的 numberStyle 作默认）
  {
    std::wstring ns = RegGetStr(L"NumberStyle", L"");
    if (!ns.empty()) UiSetNumberStyle(ns);
  }
  UiShowDemo(); // 换肤即预览：弹出示例候选窗
}

// ---- 主窗口 ----

static LRESULT CALLBACK MainProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
  // explorer 重启后会向所有顶层窗口广播 TaskbarCreated 注册消息。托盘程序必须在这里
  // 重新 Shell_NotifyIcon(NIM_ADD)，否则图标会**永久消失** —— 这正是排查过程中我为了
  // 刷新托盘缓存反复重启 explorer 之后，图标再也看不到的原因（NIM_ADD 是启动时发一次，
  // 之后没人再补）。
  static UINT s_wmTaskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");
  if (s_wmTaskbarCreated && msg == s_wmTaskbarCreated) {
    Shell_NotifyIconW(NIM_DELETE, &g_nid); // 先删掉旧登记，避免重复项
    BOOL back = Shell_NotifyIconW(NIM_ADD, &g_nid);
    wchar_t tmp2[MAX_PATH] = {};
    DWORD tn2 = GetTempPathW(MAX_PATH, tmp2);
    if (tn2 && tn2 < MAX_PATH - 26) {
      lstrcatW(tmp2, L"nysrf-tray.log");
      FILE* fp2 = nullptr;
      if (_wfopen_s(&fp2, tmp2, L"ab") == 0 && fp2) {
        fprintf(fp2, "tray: TaskbarCreated -> NIM_ADD=%d\n", (int)back);
        fclose(fp2);
      }
    }
    return 0;
  }  switch (msg) {
    case NYSRF_WM_STATE: {
      UiUpdate* u = (UiUpdate*)lp;
      if (u) {
        // 【状态过期检查】组合态是每个会话一份，候选窗是全局一个。
        // 如果这条状态来自 A 程序（组合到一半），而用户已经切到 B 程序，
        // 就不能再拿它去驱动候选窗，否则那个窗口会一直挂在屏幕上。
        // 判据：状态里记录的前台窗口 != 当前前台窗口 -> 丢弃并收起候选窗。
        HWND fgNow = GetForegroundWindow();
        if (u->fgHwnd && fgNow && u->fgHwnd != fgNow) {
          if (u->resp.composing) {
            UiHideCand();   // 旧会话的组合态不再显示
          }
        } else {
          UiApply(u->resp, u->caret, u->haveCaret);
        }
        delete u;
      }
      return 0;
    }
    case NYSRF_WM_ACTIVE:
      // 本输入法被激活/取消激活：状态窗只在激活期间显示
      UiSetImeActive(wp != 0);
      return 0;
    case WM_TIMER:
      // Shift 独击的按下兜底：Chromium 类应用只送 Shift 按下不送抬起（实测 Edge），
      // 没有这个时钟在那类应用里永远切不了中英。
      if (wp == 1) {
        NysrfShiftTimerTick();
        static unsigned stTick = 0;
        if (++stTick % 8 == 0) UiRefreshStatusVisibility(); // ~500ms：全屏等外部条件变化后重估状态栏
      } else if (wp == 2) {
        UpdateOnTimer();
      }
      return 0;
    case NYSRF_WM_UPDATE: {
      UpdateInfo* info = (UpdateInfo*)lp;
      if (!info) return 0;
      UpdateApplyResult(info);
      SettingsRefresh();
      if (info->ok && info->newer) {
        const std::wstring seen = []() {
          wchar_t buf[64] = {};
          DWORD cb = sizeof(buf);
          if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\nysrf", L"LastNotifiedRelease",
                           RRF_RT_REG_SZ, nullptr, buf, &cb) == ERROR_SUCCESS)
            return std::wstring(buf);
          return std::wstring();
        }();
        const bool already = !info->manual && seen == info->remote;
        if (!already) {
          NOTIFYICONDATAW tip = g_nid;
          tip.uFlags = NIF_INFO;
          wcscpy_s(tip.szInfoTitle, L"nysrf 有新版本");
          std::wstring body = L"当前 " + info->local + L"，最新 " + info->remote + L"。点击打开下载页。";
          wcsncpy_s(tip.szInfo, body.c_str(), _TRUNCATE);
          tip.dwInfoFlags = NIIF_INFO;
          Shell_NotifyIconW(NIM_MODIFY, &tip);
          HKEY hk;
          if (RegCreateKeyW(HKEY_CURRENT_USER, L"Software\\nysrf", &hk) == ERROR_SUCCESS) {
            RegSetValueExW(hk, L"LastNotifiedRelease", 0, REG_SZ, (const BYTE*)info->remote.c_str(),
                           (DWORD)(info->remote.size() + 1) * 2);
            RegCloseKey(hk);
          }
        }
        if (info->manual) {
          std::wstring ask = L"发现新版本 " + info->remote + L"（当前 " + info->local +
                             L"）。\n是否打开下载页面？";
          if (MessageBoxW(h, ask.c_str(), L"nysrf 检查更新", MB_YESNO | MB_ICONINFORMATION) == IDYES)
            UpdateOpenPage();
        }
      } else if (info->manual) {
        std::wstring msg = info->ok ? (L"当前已是最新版本 " + info->local)
                                    : (info->error.empty() ? L"检查更新失败" : info->error);
        MessageBoxW(h, msg.c_str(), L"nysrf 检查更新", MB_OK | MB_ICONINFORMATION);
      }
      delete info;
      return 0;
    }
    case NYSRF_WM_TRAY:
      if (lp == WM_RBUTTONUP || lp == WM_LBUTTONUP) UiShowMenuAt(h);
      else if (lp == NIN_BALLOONUSERCLICK) UpdateOpenPage();
      return 0;
    case WM_COMMAND:
      switch (LOWORD(wp)) {
        case 200:
          UiSetVertical(true);
          RegSetStr(L"layout", L"v");
          g_engineShared.horizontal = false; // 竖排：←/→ 回归拼音光标移动
          return 0;
        case 201:
          UiSetVertical(false);
          RegSetStr(L"layout", L"h");
          g_engineShared.horizontal = true; // 横排：←/→ 移选中项并自动跨页
          return 0;
        case 300:
          SetAutostart(!AutostartOn());
          return 0;
        case 301: {
          const bool on = !EnSuggestOn();
          RegSetDword(L"EnSuggest", on ? 1 : 0);
          g_engineShared.enSuggest = on; // 引擎每个键都读它，立即生效
          return 0;
        }
        case 400:
        case 401:
        case 402:
        case 403: {
          g_selectStyle = kSelectStyles[LOWORD(wp) - 400];
          RegSetStr(L"SelectStyle", g_selectStyle.c_str());
          UiSetSelectStyle(g_selectStyle);
          UiShowDemo(); // 立刻弹预览，直接看到效果
          return 0;
        }
        case 302: { // B1b: 模糊音开关
          const bool on = !FuzzyOn();
          RegSetDword(L"Fuzzy", on ? 1 : 0);
          g_engineShared.fuzzy = on;
          return 0;
        }
        case 303:
          UpdateCheckNow(true);
          return 0;
        case 304:
          UpdateSetAuto(!UpdateAutoOn());
          return 0;
        case 500:
          OpenSettingsDialog();
          return 0;
        case 999:
          DestroyWindow(h);
          return 0;
        default:
          if (LOWORD(wp) >= 100 && LOWORD(wp) < 100 + (int)g_themeFiles.size()) {
            ApplyThemeByName(g_themeFiles[LOWORD(wp) - 100]);
          }
          return 0;
      }
    case WM_DESTROY:
      Shell_NotifyIconW(NIM_DELETE, &g_nid);
      PostQuitMessage(0);
      return 0;
  }
  return DefWindowProcW(h, msg, wp, lp);
}

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE, PWSTR, int) {
  // --settings：给「开始菜单 → 设置」快捷方式用。已在运行时通知现有实例打开设置窗。
  const bool wantSettings = (wcsstr(GetCommandLineW(), L"--settings") != nullptr);
  HANDLE mutex = CreateMutexW(nullptr, TRUE, L"Local\\nysrf-server");
  if (mutex && GetLastError() == ERROR_ALREADY_EXISTS) {
    if (wantSettings) {
      // 等托盘窗口出现（另一实例可能刚启动），再让它打开设置
      for (int i = 0; i < 30; ++i) {
        HWND h = FindWindowW(L"nysrf_main", nullptr);
        if (h) {
          PostMessageW(h, WM_COMMAND, 500, 0);
          break;
        }
        Sleep(100);
      }
    }
    return 0;
  }
  // 显式声明 DPI 感知（PerMonitorV2 优先，退回 SetProcessDPIAware）。
  // 不声明的话：150% 缩放下窗口物理客户区只有设计尺寸的 2/3，绘制内容右侧/底部会被裁掉。
  if (!SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2))
    SetProcessDPIAware();

  g_themeName = RegGetStr(L"theme", L"05-qingzhu");
  bool vertical = RegGetStr(L"layout", L"h") == L"v";
  g_engineShared.horizontal = !vertical; // 横排时引擎把组合中的 ←/→ 当"移选中+跨页"
  // 选中候选的高亮样式：托盘菜单里手动选，空串表示沿用主题文件里的设置
  g_selectStyle = RegGetStr(L"SelectStyle", L"");
  g_engineShared.fuzzy = FuzzyOn();   // B1b: 模糊音开关
  g_engineShared.shuangpin = ShuangpinOn();   // 双拼

  if (!UiInit(hInst)) return 1;
  ScanThemes();
  UiSetTheme(ThemePath(g_themeName).c_str());
  // --settings（开始菜单「设置」快捷方式）：首个实例启动后自开设置窗
  if (wantSettings) PostMessageW(g_hMainUi, WM_COMMAND, 500, 0);
  if (!g_selectStyle.empty()) UiSetSelectStyle(g_selectStyle);
  // 序号样式：托盘菜单手动选过就以注册表为准（主题文件里的 numberStyle 作默认）
  {
    std::wstring ns = RegGetStr(L"NumberStyle", L"");
    if (!ns.empty()) UiSetNumberStyle(ns);
  } // 用户手动选过的高亮样式优先
  UiSetVertical(vertical);
  EngineLoadShared(&g_engineShared, ExeDir());
  g_engineShared.enSuggest = EnSuggestOn(); // 英文联想开关（托盘菜单可切）
  // 属性设置页的输出形态/状态栏开关（注册表持久化，页面改动走对应 setter 即时生效）
  g_engineShared.traditional = RegGetDword(L"Traditional", 0) != 0;
  g_engineShared.fullWidth = RegGetDword(L"FullWidth", 0) != 0;
  g_engineShared.defaultEnglish = RegGetDword(L"DefaultEnglish", 0) != 0;
  UiSetFullWidthUi(g_engineShared.fullWidth);
  UiSetStatusPrefs(RegGetDword(L"StatusHidden", 1) != 0, // 参考图默认：隐藏状态栏=开
                   RegGetDword(L"StatusDocked", 0) != 0,
                   RegGetDword(L"HideFullscreen", 0) != 0);
  UiSetImeIndicator(RegGetDword(L"ImeIndicator", 0) != 0);

  WNDCLASSEXW wc{};
  wc.cbSize = sizeof(wc);
  wc.lpfnWndProc = MainProc;
  wc.hInstance = hInst;
  wc.lpszClassName = L"nysrf_main";
  RegisterClassExW(&wc);
  g_hMainUi = CreateWindowExW(0, L"nysrf_main", L"nysrf", WS_OVERLAPPEDWINDOW, 0, 0, 0, 0, nullptr,
                              nullptr, hInst, nullptr);

  g_nid.cbSize = sizeof(g_nid);
  g_nid.hWnd = g_hMainUi;
  g_nid.uID = 1;
  g_nid.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
  g_nid.uCallbackMessage = NYSRF_WM_TRAY;
  // 托盘图标：之前这里一直是 LoadIconW(nullptr, IDI_APPLICATION) —— **系统的通用图标**，
  // 缩到 16px 就是用户看到的那个灰白糊块。
  // 注：我早前改过一次这里，但那次 pwsh 因引号嵌套整体解析失败（PowerShell 先解析整个
  // 脚本再执行），改动根本没落盘，而我没复查就以为已生效 —— 这个教训记在这里。
  // 现在用 LoadImage 直接取**小图标尺寸**（托盘是 16px，取 48px 再缩会糊），
  // 失败再回退 ExtractIconEx，最后才回退系统图标。
  {
    int cx = GetSystemMetrics(SM_CXSMICON), cy = GetSystemMetrics(SM_CYSMICON);
    HICON ic = (HICON)LoadImageW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(201), IMAGE_ICON,
                                 cx, cy, LR_DEFAULTCOLOR);
    if (!ic) {
      wchar_t exePath[MAX_PATH] = {};
      GetModuleFileNameW(nullptr, exePath, MAX_PATH);
      // 注意：变量名不能叫 small —— Windows 头文件里 `#define small char`（rpcndr.h），
      // 用它作变量名会直接编译报错 "error C2062: 意外的类型 char"。
      HICON icoLg = nullptr, icoSm = nullptr;
      if (ExtractIconExW(exePath, 0, &icoLg, &icoSm, 1) > 0) {
        ic = icoSm ? icoSm : icoLg;
        if (icoLg && icoSm) DestroyIcon(icoLg);
      }
    }
    g_nid.hIcon = ic ? ic : LoadIconW(nullptr, IDI_APPLICATION);
  }
  wcscpy_s(g_nid.szTip, L"nysrf 输入法");
  BOOL addOk = Shell_NotifyIconW(NIM_ADD, &g_nid);
  {
    // 托盘图标诊断：把"到底有没有加进去、在不在可见区"写进日志。
    // 用户反馈托盘看不到 logo，但提示气泡是 "nysrf 输入法"，说明图标对象是存在的 ——
    // 那问题就在于它是不是被 Windows 收进了溢出区（^）。Shell_NotifyIconGetRect 是
    // 权威判据：只有**可见**的图标才能查到矩形，被收进溢出区的会返回失败。
    wchar_t tmp[MAX_PATH] = {};
    DWORD tn = GetTempPathW(MAX_PATH, tmp);
    if (tn && tn < MAX_PATH - 24) {
      lstrcatW(tmp, L"nysrf-tray.log");
      FILE* fp = nullptr;
      if (_wfopen_s(&fp, tmp, L"ab") == 0 && fp) {
        NOTIFYICONIDENTIFIER id{};
        id.cbSize = sizeof(id);
        id.hWnd = g_nid.hWnd;
        id.uID = g_nid.uID;
        RECT rc{};
        HRESULT hr = Shell_NotifyIconGetRect(&id, &rc);
        // 顺手验证句柄是不是真图标：坏的句柄会得到 0x0 尺寸
        int iw = 0, ih = 0, ibpp = 0;
        {
          ICONINFO ci{};
          if (g_nid.hIcon && GetIconInfo(g_nid.hIcon, &ci)) {
            BITMAP bm{};
            if (ci.hbmColor && GetObjectW(ci.hbmColor, sizeof(bm), &bm)) {
              iw = bm.bmWidth; ih = bm.bmHeight; ibpp = bm.bmBitsPixel;
            }
            if (ci.hbmColor) DeleteObject(ci.hbmColor);
            if (ci.hbmMask) DeleteObject(ci.hbmMask);
          }
        }
        fprintf(fp, "tray: NIM_ADD=%d hwnd=%p uID=%u icon=%p(%dx%d/%dbpp) GetRect hr=0x%08lX", (int)addOk,
                (void*)g_nid.hWnd, (unsigned)g_nid.uID, (void*)g_nid.hIcon, iw, ih, ibpp, (unsigned long)hr);
        // 注意 S_FALSE 的含义：Shell_NotifyIconGetRect 返回 S_OK 才是"在可见区"，
        // 返回 S_FALSE 表示图标被收进了溢出区（^）—— 用 SUCCEEDED() 判断会把
        // S_FALSE 误当成功（第一版就因此打印了错误的"可见"）。
        if (hr == S_OK)
          fprintf(fp, "  rect=%ld,%ld,%ld,%ld (在可见区)\n", rc.left, rc.top, rc.right, rc.bottom);
        else
          fprintf(fp, "  (不在可见区：被 Windows 收进溢出区 ^，需在 设置->个性化->任务栏 里打开)\n");
        fclose(fp);
      }
    }
  }

  // 用 NysrfPipeStart 而不是裸 CreateThread：它会保存线程句柄，
  // 否则 NysrfPipeStop 里的 g_thread 永远是空、等不到管道线程收尾。
  NysrfPipeStart();
  SetTimer(g_hMainUi, 1, 60, nullptr); // Shift 独击按下兜底时钟（见 NysrfShiftTimerTick）
  // 鼠标钩子：Shift 独击判断要排除"按住 Shift 在点选/框选/滚轮"
  g_mouseHook = SetWindowsHookExW(WH_MOUSE_LL, NysrfMouseHookProc, GetModuleHandleW(nullptr), 0);
  CaptureStartup(g_hMainUi); // 截图：按注册表配置挂全局快捷键（设置窗「属性设置」页可改）
  UpdateInit(g_hMainUi);

  MSG msg;
  while (GetMessageW(&msg, nullptr, 0, 0)) {
    if (msg.message == WM_HOTKEY && CaptureOnHotkey(msg.wParam)) continue; // 截图热键自行处理
    TranslateMessage(&msg);
    DispatchMessageW(&msg);
  }
  NysrfPipeStop();
  UpdateShutdown();
  UiShutdown();
  return 0;
}
