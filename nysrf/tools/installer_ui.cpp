// nysrf 安装/卸载图形界面（原生 Win32，不再依赖 PowerShell 窗体）
//
// 用法：
//   installer_ui.exe /dir:<解压目录>            安装模式
//   installer_ui.exe /dir:<解压目录> /uninstall  卸载模式
//   installer_ui.exe /preview                   只显示界面（调试/截图，不提权、不安装）
//
// 安装/卸载逻辑仍由同目录的 install.ps1 / uninstall.ps1 完成；
// 这里只负责原生界面：选择安装位置、显示实时日志、进度和完成状态。
// 子进程用 CREATE_NO_WINDOW 隐藏启动，界面本身是原生窗口，不会再出现 PowerShell 黑窗。
#include <windows.h>
#include <windowsx.h>
#include <commctrl.h>
#include <shlobj.h>
#include <shellapi.h>
#include <string>
#include <vector>

#pragma comment(lib, "comctl32.lib")
#pragma comment(lib, "comdlg32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "advapi32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "user32.lib")

// ---------------- 控件 ID ----------------
enum {
  IDC_TITLE = 100,
  IDC_CLOSE,
  IDC_LICENSE,
  IDC_LINK_LIC,
  IDC_CUSTOM,
  IDC_PATHLABEL,
  IDC_PATH,
  IDC_BROWSE,
  IDC_INSTALL,
  IDC_CANCEL,
  IDC_PGTITLE,
  IDC_PGDIR,
  IDC_LOG,
  IDC_PROGRESS,
  IDC_DONE,
  IDC_UNINSTALL,   // 欢迎页的「卸载」按钮（仅检测到已安装时出现）
  IDC_DELDATA,
  IDC_SPACE,
  IDC_RB_UPGRADE,     // 升级页：单选「升级」
  IDC_RB_UNINSTALL,   // 升级页：单选「卸载」
  IDC_UPG_HINT,       // 升级页："检测到已安装…" 说明
};

static HINSTANCE g_hInst = nullptr;
static HWND g_hWnd = nullptr;
static HFONT g_fontUi = nullptr;
static HFONT g_fontTitle = nullptr;
static HFONT g_fontBig = nullptr;
static HFONT g_fontPage = nullptr;
static HFONT g_fontSmall = nullptr;
static HFONT g_fontLog = nullptr;
static HBRUSH g_bgWhite = nullptr;
static HICON g_iconBig = nullptr;

static bool g_uninstall = false;
static bool g_noLicense = false;   // 升级模式：不显示协议勾选，主按钮直接可用
static bool g_preview = false;
static bool g_auto = false;
static bool g_expand = false;
static std::wstring g_preDir;
static bool g_installing = false;
static bool g_done = false;
static bool g_logPage = false;
static std::wstring g_extractDir;
static std::wstring g_installDir;
static std::wstring g_version = L"1.0.1";
static std::wstring g_logPath;
static HANDLE g_hProc = nullptr;
static DWORD g_procExit = STILL_ACTIVE;

static const COLORREF kBrand = RGB(255, 106, 0);
static const COLORREF kBrandDark = RGB(226, 82, 0);
static const COLORREF kText = RGB(51, 51, 51);
static const COLORREF kGray = RGB(120, 120, 120);

// ---------------- 小工具 ----------------
static std::wstring ExeDir() {
  wchar_t p[MAX_PATH] = L"";
  GetModuleFileNameW(nullptr, p, MAX_PATH);
  std::wstring s = p;
  size_t i = s.find_last_of(L"\\/");
  if (i != std::wstring::npos) s = s.substr(0, i);
  return s;
}

static bool IsElevated() {
  HANDLE tok = nullptr;
  if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &tok)) return false;
  TOKEN_ELEVATION te{};
  DWORD sz = sizeof(te);
  bool ok = GetTokenInformation(tok, TokenElevation, &te, sizeof(te), &sz) && te.TokenIsElevated;
  CloseHandle(tok);
  return ok;
}

static std::wstring RegString(HKEY root, const wchar_t* sub, const wchar_t* name) {
  HKEY k = nullptr;
  if (RegOpenKeyExW(root, sub, 0, KEY_READ, &k) != ERROR_SUCCESS) return L"";
  wchar_t buf[512] = L"";
  DWORD cb = sizeof(buf), type = 0;
  std::wstring v;
  if (RegQueryValueExW(k, name, nullptr, &type, (LPBYTE)buf, &cb) == ERROR_SUCCESS) v = buf;
  RegCloseKey(k);
  return v;
}

static std::wstring RegInstallLocation();  // 定义在后面，这里先声明

// 已安装的版本号（没有则空）
static std::wstring InstalledVersion() {
  return RegString(HKEY_LOCAL_MACHINE,
                   L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\nysrf",
                   L"DisplayVersion");
}

// 是否已经装过（注册表有 InstallLocation 且目录里确实有引擎）
static bool IsInstalled() {
  const std::wstring loc = RegInstallLocation();
  if (loc.empty()) return false;
  return GetFileAttributesW((loc + L"\\nysrf_server.exe").c_str()) != INVALID_FILE_ATTRIBUTES;
}

static std::wstring RegInstallLocation() {
  return RegString(HKEY_LOCAL_MACHINE,
                   L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\nysrf",
                   L"InstallLocation");
}

static std::wstring DefaultInstallDir() {
  wchar_t pf[MAX_PATH] = L"";
  if (GetEnvironmentVariableW(L"ProgramFiles", pf, MAX_PATH) == 0) wcscpy_s(pf, L"C:\\Program Files");
  return std::wstring(pf) + L"\\nysrf";
}

static std::wstring NormalizeDir(std::wstring d) {
  // 去空白/引号/结尾反斜杠；盘符根（D:\ 或 D:）落到 D:\nysrf
  size_t b = d.find_first_not_of(L" \t\r\n\"");
  size_t e = d.find_last_not_of(L" \t\r\n\"");
  if (b == std::wstring::npos) return DefaultInstallDir();
  d = d.substr(b, e - b + 1);
  while (d.size() > 3 && (d.back() == L'\\' || d.back() == L'/')) d.pop_back();
  if (d.size() == 2 && d[1] == L':') d += L"\\nysrf";
  if (d.size() == 3 && d[1] == L':' && (d[2] == L'\\' || d[2] == L'/')) d += L"nysrf";
  return d;
}

static void SetFont(HWND h, HFONT f) { SendMessageW(h, WM_SETFONT, (WPARAM)f, TRUE); }

static HWND MakeButton(const wchar_t* text, int x, int y, int w, int h, int id, bool ownerDraw) {
  HWND c = CreateWindowExW(0, L"BUTTON", text, WS_CHILD | WS_VISIBLE | WS_TABSTOP | (ownerDraw ? BS_OWNERDRAW : BS_PUSHBUTTON),
                           x, y, w, h, g_hWnd, (HMENU)(INT_PTR)id, g_hInst, nullptr);
  SetFont(c, g_fontUi);
  return c;
}

// ---------------- 绘制 ----------------
static void DrawBrandButton(const DRAWITEMSTRUCT* di) {
  RECT r = di->rcItem;
  HDC dc = di->hDC;
  bool pressed = (di->itemState & ODS_SELECTED) != 0;
  bool disabled = (di->itemState & ODS_DISABLED) != 0;
  COLORREF c = disabled ? RGB(220, 220, 220) : (pressed ? kBrandDark : kBrand);
  HBRUSH br = CreateSolidBrush(c);
  FillRect(dc, &r, br);
  DeleteObject(br);
  SetBkMode(dc, TRANSPARENT);
  SetTextColor(dc, disabled ? RGB(150, 150, 150) : RGB(255, 255, 255));
  wchar_t text[128] = L"";
  GetWindowTextW(di->hwndItem, text, 128);
  HFONT old = (HFONT)SelectObject(dc, g_fontBig);
  DrawTextW(dc, text, -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
  SelectObject(dc, old);
}

static void PaintHeader(HDC dc, int w) {
  RECT r = {0, 43, w, 43 + 132};
  // 简单的竖向渐变（逐行填充，避免依赖 msimg32）
  for (int y = r.top; y < r.bottom; ++y) {
    int t = (y - r.top) * 100 / (r.bottom - r.top);
    int rr = 255, gg = 122 - t * 32 / 100, bb = 26 - t * 26 / 100;
    HBRUSH br = CreateSolidBrush(RGB(rr, gg, bb));
    RECT line = {r.left, y, r.right, y + 1};
    FillRect(dc, &line, br);
    DeleteObject(br);
  }
  if (g_iconBig) {
    DrawIconEx(dc, 34, 43 + 26, g_iconBig, 80, 80, 0, nullptr, DI_NORMAL);
  }
  SetBkMode(dc, TRANSPARENT);
  SetTextColor(dc, RGB(255, 255, 255));
  HFONT old = (HFONT)SelectObject(dc, g_fontTitle);
  RECT rt = {132, 43 + 34, w - 20, 43 + 80};
  DrawTextW(dc, g_uninstall ? L"卸载 nysrf 拼音输入法" : L"nysrf 拼音输入法", -1, &rt,
            DT_LEFT | DT_SINGLELINE | DT_VCENTER);
  SelectObject(dc, g_fontSmall);
  RECT rs = {136, 43 + 84, w - 20, 43 + 108};
  DrawTextW(dc, L"简洁 · 流畅 · 无广告 · 完全本地运行", -1, &rs, DT_LEFT | DT_SINGLELINE);
  RECT rv = {136, 43 + 106, w - 20, 43 + 126};
  {
    wchar_t vt[64];
    swprintf_s(vt, L"版本 %s", g_version.c_str());
    DrawTextW(dc, vt, -1, &rv, DT_LEFT | DT_SINGLELINE);
  }
  SelectObject(dc, old);
}

// ---------------- 流程 ----------------
static void SwitchToLogPage(const std::wstring& dir);

static void ReadLogTail() {
  HWND log = GetDlgItem(g_hWnd, IDC_LOG);
  if (!log) return;
  HANDLE f = CreateFileW(g_logPath.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                         OPEN_EXISTING, 0, nullptr);
  if (f == INVALID_HANDLE_VALUE) return;
  LARGE_INTEGER size{};
  GetFileSizeEx(f, &size);
  const LONGLONG kTail = 16000;
  LONGLONG start = size.QuadPart > kTail ? size.QuadPart - kTail : 0;
  LARGE_INTEGER pos{};
  pos.QuadPart = start;
  SetFilePointerEx(f, pos, nullptr, FILE_BEGIN);
  std::string buf;
  buf.resize((size_t)(size.QuadPart - start));
  DWORD got = 0;
  if (!buf.empty()) ReadFile(f, &buf[0], (DWORD)buf.size(), &got, nullptr);
  buf.resize(got);
  CloseHandle(f);
  if (buf.empty()) return;
  int n = MultiByteToWideChar(CP_UTF8, 0, buf.data(), (int)buf.size(), nullptr, 0);
  std::wstring w(n, 0);
  MultiByteToWideChar(CP_UTF8, 0, buf.data(), (int)buf.size(), &w[0], n);
  // 去掉 Start-Transcript 的头部（**** 块、用户名/PSVersion 等），只显示安装步骤
  size_t mark = w.find(L"=== nysrf");
  if (mark != std::wstring::npos) w = w.substr(mark);
  std::wstring cur;
  int len = GetWindowTextLengthW(log);
  if (len > 0) {
    cur.resize(len + 1);
    GetWindowTextW(log, &cur[0], len + 1);
    cur.resize(len);
  }
  if (cur != w) {
    SetWindowTextW(log, w.c_str());
    SendMessageW(log, EM_SETSEL, (WPARAM)-1, (LPARAM)-1);
    SendMessageW(log, EM_SCROLLCARET, 0, 0);
    SendMessageW(log, WM_VSCROLL, SB_BOTTOM, 0);
  }
}

static void StartScript() {
  std::wstring script = g_extractDir + (g_uninstall ? L"\\uninstall.ps1" : L"\\install.ps1");
  if (GetFileAttributesW(script.c_str()) == INVALID_FILE_ATTRIBUTES) {
    MessageBoxW(g_hWnd, L"找不到安装脚本（解压不完整）。", L"nysrf", MB_ICONERROR);
    return;
  }
  std::wstring cmd = L"powershell.exe -NoProfile -WindowStyle Hidden -ExecutionPolicy Bypass -File \"";
  cmd += script + L"\" -InstallDir \"" + g_installDir + L"\"";
  if (g_uninstall) {
    cmd += L" -NoPause";
    HWND chk = GetDlgItem(g_hWnd, IDC_DELDATA);
    if (chk && SendMessageW(chk, BM_GETCHECK, 0, 0) == BST_CHECKED)
      cmd += L" -DeleteUserData";
    else
      cmd += L" -KeepUserWords";
  }
  SetEnvironmentVariableW(L"NYSRF_NO_PAUSE", L"1");
  STARTUPINFOW si{};
  si.cb = sizeof(si);
  PROCESS_INFORMATION pi{};
  std::wstring buf = cmd;
  if (!CreateProcessW(nullptr, buf.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si,
                      &pi)) {
    MessageBoxW(g_hWnd, L"无法启动安装脚本。", L"nysrf", MB_ICONERROR);
    return;
  }
  CloseHandle(pi.hThread);
  if (g_hProc) CloseHandle(g_hProc);
  g_hProc = pi.hProcess;
  g_procExit = STILL_ACTIVE;

  std::wstring tmp;
  wchar_t t[MAX_PATH] = L"";
  GetTempPathW(MAX_PATH, t);
  tmp = t;
  g_logPath = tmp + (g_uninstall ? L"nysrf-uninstall.log" : L"nysrf-install.log");
  DeleteFileW(g_logPath.c_str());

  g_installing = true;
  SetTimer(g_hWnd, 1, 300, nullptr);
}

static void SwitchToLogPage(const std::wstring& dir) {
  g_installDir = dir;
  g_logPage = true;
  // 第一页控件隐藏
  for (int id : {IDC_LICENSE, IDC_LINK_LIC, IDC_CUSTOM, IDC_PATHLABEL, IDC_PATH, IDC_BROWSE, IDC_SPACE}) {
    HWND c = GetDlgItem(g_hWnd, id);
    if (c) ShowWindow(c, SW_HIDE);
  }
  // 第二页控件显示
  for (int id : {IDC_PGTITLE, IDC_PGDIR, IDC_LOG, IDC_PROGRESS, IDC_DONE}) {
    HWND c = GetDlgItem(g_hWnd, id);
    if (c) ShowWindow(c, SW_SHOW);
  }
  HWND btn = GetDlgItem(g_hWnd, IDC_INSTALL);
  if (btn) {
    SetWindowTextW(btn, g_uninstall ? L"卸载中..." : L"安装中...");
    EnableWindow(btn, FALSE);
    ShowWindow(btn, SW_HIDE);  // 日志页用底部的“完成”按钮，旧的安装按钮要藏起来
  }
  HWND cancel = GetDlgItem(g_hWnd, IDC_CANCEL);
  if (cancel) ShowWindow(cancel, SW_HIDE);
  HWND unbtn = GetDlgItem(g_hWnd, IDC_UNINSTALL);
  if (unbtn) ShowWindow(unbtn, SW_HIDE);
  // 「完成」按钮：安装过程中必须禁用（灰掉），只有脚本全部跑完才能点。
  // 之前它一出现就是可用的，安装中途点一下就把窗口关了，看不到日志也看不到失败原因。
  HWND doneBtn = GetDlgItem(g_hWnd, IDC_DONE);
  if (doneBtn) {
    SetWindowTextW(doneBtn, g_uninstall ? L"卸载中…" : L"安装中…");
    EnableWindow(doneBtn, FALSE);
    ShowWindow(doneBtn, SW_SHOW);
  }
  wchar_t t[512];
  swprintf_s(t, g_uninstall ? L"正在卸载…" : L"正在安装…");
  SetWindowTextW(GetDlgItem(g_hWnd, IDC_PGTITLE), t);
  std::wstring d = (g_uninstall ? L"安装目录：" : L"安装位置：") + g_installDir;
  SetWindowTextW(GetDlgItem(g_hWnd, IDC_PGDIR), d.c_str());
  SetWindowTextW(GetDlgItem(g_hWnd, IDC_LOG), (g_uninstall ? L"正在准备卸载…" : L"正在准备安装…"));
  InvalidateRect(g_hWnd, nullptr, TRUE);
  StartScript();
}

static void OnFinish(DWORD code) {
  g_installing = false;
  KillTimer(g_hWnd, 1);
  HWND prog = GetDlgItem(g_hWnd, IDC_PROGRESS);
  if (prog) ShowWindow(prog, SW_HIDE);
  HWND title = GetDlgItem(g_hWnd, IDC_PGTITLE);
  HWND done = GetDlgItem(g_hWnd, IDC_DONE);
  if (code == 0) {
    g_done = true;
    SetWindowTextW(title, g_uninstall ? L"卸载完成" : L"安装完成");
    if (done) {
      SetWindowTextW(done, L"完成");
      ShowWindow(done, SW_SHOW);
      EnableWindow(done, TRUE);
    }
  } else {
    wchar_t t[128];
    swprintf_s(t, g_uninstall ? L"卸载未完全成功（退出码 %lu）" : L"安装失败（退出码 %lu）", code);
    SetWindowTextW(title, t);
    if (done) {
      SetWindowTextW(done, L"关闭");
      ShowWindow(done, SW_SHOW);
      EnableWindow(done, TRUE);
    }
  }
  InvalidateRect(g_hWnd, nullptr, TRUE);
}

// ---------------- 窗口过程 ----------------
static unsigned long long DirSize(const std::wstring& dir) {
  unsigned long long total = 0;
  std::wstring pat = dir + L"\\*";
  WIN32_FIND_DATAW fd{};
  HANDLE fh = FindFirstFileW(pat.c_str(), &fd);
  if (fh == INVALID_HANDLE_VALUE) return 0;
  do {
    std::wstring name = fd.cFileName;
    if (name == L"." || name == L"..") continue;
    std::wstring p = dir + L"\\" + name;
    if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) total += DirSize(p);
    else total += ((unsigned long long)fd.nFileSizeHigh << 32) | fd.nFileSizeLow;
  } while (FindNextFileW(fh, &fd));
  FindClose(fh);
  return total;
}

static std::wstring HumanSize(unsigned long long n) {
  wchar_t b[64];
  if (n >= (1ULL << 30)) swprintf_s(b, L"%.1f GB", n / 1073741824.0);
  else if (n >= (1ULL << 20)) swprintf_s(b, L"%.1f MB", n / 1048576.0);
  else swprintf_s(b, L"%.0f KB", n / 1024.0);
  return b;
}

static void UpdateSpaceLabel() {
  HWND lab = GetDlgItem(g_hWnd, IDC_SPACE);
  if (!lab) return;
  wchar_t buf[MAX_PATH * 2] = L"";
  GetWindowTextW(GetDlgItem(g_hWnd, IDC_PATH), buf, MAX_PATH * 2);
  std::wstring dir = NormalizeDir(buf);
  std::wstring root = dir.size() >= 3 ? dir.substr(0, 3) : L"C:\\";
  ULARGE_INTEGER freeB{}, totalB{}, totalFree{};
  unsigned long long avail = 0;
  if (GetDiskFreeSpaceExW(root.c_str(), &freeB, &totalB, &totalFree)) avail = freeB.QuadPart;
  unsigned long long need = DirSize(g_extractDir + L"\\payload");
  if (need == 0) need = 60ULL * 1024 * 1024;
  wchar_t text[256];
  swprintf_s(text, L"所需空间：%s    可用空间：%s", HumanSize(need).c_str(), HumanSize(avail).c_str());
  SetWindowTextW(lab, text);
}

static LRESULT CALLBACK WndProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
  switch (msg) {
    case WM_CREATE: {
      g_hWnd = h;
      HDC dc = GetDC(h);
      g_fontUi = CreateFontW(-14, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0,
                             L"Microsoft YaHei UI");
      g_fontTitle = CreateFontW(-30, 0, 0, 0, FW_BOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0,
                                L"Microsoft YaHei UI");
      g_fontBig = CreateFontW(-20, 0, 0, 0, FW_BOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0,
                              L"Microsoft YaHei UI");
      g_fontPage = CreateFontW(-22, 0, 0, 0, FW_BOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0,
                               L"Microsoft YaHei UI");
      g_fontSmall = CreateFontW(-14, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0,
                                L"Microsoft YaHei UI");
      g_fontLog = CreateFontW(-13, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0,
                              L"Consolas");
      ReleaseDC(h, dc);
      g_bgWhite = CreateSolidBrush(RGB(255, 255, 255));
      g_iconBig = (HICON)LoadImageW(g_hInst, MAKEINTRESOURCEW(1), IMAGE_ICON, 96, 96, LR_DEFAULTCOLOR);

      // 标题栏
      CreateWindowExW(0, L"STATIC", L"nysrf 拼音输入法", WS_CHILD | WS_VISIBLE | SS_LEFT, 50, 12, 300, 24,
                      h, (HMENU)IDC_TITLE, g_hInst, nullptr);
      HWND close = CreateWindowExW(0, L"STATIC", L"✕", WS_CHILD | WS_VISIBLE | SS_NOTIFY | SS_CENTER,
                                   584, 8, 26, 26, h, (HMENU)IDC_CLOSE, g_hInst, nullptr);
      SetFont(close, g_fontUi);

      // 第一页
      HWND lic = CreateWindowExW(0, L"BUTTON", L"我已阅读并同意《许可协议》", WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX,
                                 34, 190, 220, 24, h, (HMENU)IDC_LICENSE, g_hInst, nullptr);
      SetFont(lic, g_fontUi);
      HWND link = CreateWindowExW(0, L"STATIC", L"查看协议", WS_CHILD | WS_VISIBLE | SS_NOTIFY, 268, 192, 80, 22,
                                 h, (HMENU)IDC_LINK_LIC, g_hInst, nullptr);
      SetFont(link, g_fontUi);
      HWND custom = CreateWindowExW(0, L"STATIC", L"自定义安装", WS_CHILD | WS_VISIBLE | SS_NOTIFY, 34, 222, 100, 22,
                                   h, (HMENU)IDC_CUSTOM, g_hInst, nullptr);
      SetFont(custom, g_fontUi);
      HWND plabel = CreateWindowExW(0, L"STATIC", L"安装到：", WS_CHILD, 34, 252, 78, 22, h, (HMENU)IDC_PATHLABEL,
                                  g_hInst, nullptr);
      SetFont(plabel, g_fontUi);
      HWND path = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"", WS_CHILD | ES_AUTOHSCROLL, 112, 248, 368, 26, h,
                                (HMENU)IDC_PATH, g_hInst, nullptr);
      SetFont(path, g_fontUi);
      HWND browse = CreateWindowExW(0, L"BUTTON", L"浏览...", WS_CHILD | BS_PUSHBUTTON, 488, 248, 90, 26, h,
                                   (HMENU)IDC_BROWSE, g_hInst, nullptr);
      SetFont(browse, g_fontUi);
      HWND space = CreateWindowExW(0, L"STATIC", L"", WS_CHILD | WS_VISIBLE, 34, 278, 520, 20, h, (HMENU)IDC_SPACE, g_hInst, nullptr);
      SetFont(space, g_fontSmall);
      // 已装旧版本时：主按钮改「升级到 vX.Y.Z」，下面显示出当前版本
      const bool installed = IsInstalled();
      const std::wstring iv = InstalledVersion();
      // 升级时必须沿用**已安装目录**：原来这里永远用 DefaultInstallDir()
      // （C:\\Program Files\\nysrf），已装在 D:\\nysrf 的用户点升级就会装到另一个目录去。
      {
        std::wstring initDir = g_preDir;
        if (initDir.empty() && installed) initDir = RegInstallLocation();
        if (initDir.empty()) initDir = DefaultInstallDir();
        SetWindowTextW(path, initDir.c_str());
        g_installDir = initDir;
      }
      // 升级时不允许改目录：路径框只读、隐藏「浏览...」和「自定义安装」。
      // 否则用户改一下就会把新版本装到别处，出现两个安装、旧版本残留。
      if (installed) {
        // 【升级界面精简】已安装过就直接进升级/卸载，不显示协议勾选、安装路径、
        // 磁盘空间这些"首次安装"才需要的内容 —— 用户要求升级页只留两个按钮。
        ShowWindow(lic, SW_HIDE);
        ShowWindow(link, SW_HIDE);
        ShowWindow(custom, SW_HIDE);
        ShowWindow(plabel, SW_HIDE);
        ShowWindow(path, SW_HIDE);
        ShowWindow(browse, SW_HIDE);
        ShowWindow(space, SW_HIDE);
        // 主按钮不再要求勾选协议
        g_noLicense = true;

        // 【Notepad DL 风格】改成单选：升级 / 卸载 + 下一步 / 取消
        {
          std::wstring hint = L"检测到已安装 nysrf 拼音输入法 " +
                              (iv.empty() ? std::wstring(L"旧版本") : iv) +
                              L"（" + g_installDir + L"），请选择操作：";
          HWND hh = CreateWindowExW(0, L"STATIC", hint.c_str(), WS_CHILD | WS_VISIBLE | SS_LEFT,
                                    34, 186, 540, 24, h, (HMENU)IDC_UPG_HINT, g_hInst, nullptr);
          SetFont(hh, g_fontUi);
          HWND rb1 = CreateWindowExW(0, L"BUTTON",
                                     L"升级：覆盖安装新版本，保留现有配置",
                                     WS_CHILD | WS_VISIBLE | BS_AUTORADIOBUTTON | WS_GROUP,
                                     50, 222, 500, 24, h, (HMENU)IDC_RB_UPGRADE, g_hInst, nullptr);
          SetFont(rb1, g_fontUi);
          SendMessageW(rb1, BM_SETCHECK, BST_CHECKED, 0);
          HWND rb2 = CreateWindowExW(0, L"BUTTON",
                                     L"卸载：移除现有安装，并退出本向导",
                                     WS_CHILD | WS_VISIBLE | BS_AUTORADIOBUTTON,
                                     50, 254, 500, 24, h, (HMENU)IDC_RB_UNINSTALL, g_hInst, nullptr);
          SetFont(rb2, g_fontUi);
        }
      }

      std::wstring mainText = L"安装";
      if (installed) mainText = L"下一步(&N)";
      HWND inst = MakeButton(mainText.c_str(), 376, 310, 150, 44, IDC_INSTALL, true);
      // 未勾选《许可协议》时主按钮禁用（灰），勾上才可点。
      // 卸载模式不要求勾选，所以只对安装/升级生效。
      if (!g_uninstall && !g_noLicense) {
        HWND lc = GetDlgItem(h, IDC_LICENSE);
        const bool agreed = lc && SendMessageW(lc, BM_GETCHECK, 0, 0) == BST_CHECKED;
        EnableWindow(inst, agreed);
      }
      // 升级页：两个按钮靠右，和 Notepad DL 一致
      HWND cancel = nullptr;
      const int bxMain = installed ? 356 : 376;
      const int bxCancel = installed ? 196 : 216;
      if (installed) {
        SetWindowPos(inst, nullptr, bxMain, 310, 150, 40, 0x0004);
        cancel = MakeButton(L"取消(&C)", bxCancel, 310, 150, 40, IDC_CANCEL, true);
      } else {
        cancel = MakeButton(L"取消(&C)", bxCancel, 310, 150, 44, IDC_CANCEL, true);
      }

      // 第二页（初始隐藏）
      HWND pt = CreateWindowExW(0, L"STATIC", L"正在安装…", WS_CHILD, 34, 52, 400, 38, h, (HMENU)IDC_PGTITLE,
                                g_hInst, nullptr);
      SetFont(pt, g_fontPage);
      HWND pd = CreateWindowExW(0, L"STATIC", L"安装位置：", WS_CHILD, 34, 96, 510, 22, h, (HMENU)IDC_PGDIR,
                                g_hInst, nullptr);
      SetFont(pd, g_fontSmall);
      HWND log = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"", WS_CHILD | WS_VSCROLL | ES_MULTILINE | ES_READONLY,
                                 34, 124, 552, 180, h, (HMENU)IDC_LOG, g_hInst, nullptr);
      SetFont(log, g_fontLog);
      HWND prog = CreateWindowExW(0, PROGRESS_CLASSW, nullptr, WS_CHILD | PBS_MARQUEE | PBS_SMOOTH, 34, 312, 552, 14,
                                 h, (HMENU)IDC_PROGRESS, g_hInst, nullptr);
      SendMessageW(prog, PBM_SETMARQUEE, TRUE, 30);
      HWND done = MakeButton(L"完成", 426, 336, 150, 38, IDC_DONE, true);
      for (int id : {IDC_PGTITLE, IDC_PGDIR, IDC_LOG, IDC_PROGRESS, IDC_DONE}) ShowWindow(GetDlgItem(h, id), SW_HIDE);
      SetWindowTextW(pt, g_uninstall ? L"正在卸载…" : L"正在安装…");
      (void)cancel;
      HWND del = CreateWindowExW(0, L"BUTTON", L"同时删除用户设置与学习记忆（默认保留，便于以后重装）",
                                 WS_CHILD | BS_AUTOCHECKBOX, 34, 224, 520, 24, h, (HMENU)IDC_DELDATA, g_hInst,
                                 nullptr);
      SetFont(del, g_fontUi);
      if (g_uninstall) {
        SetWindowTextW(inst, L"卸载");
        ShowWindow(lic, SW_HIDE);
        ShowWindow(GetDlgItem(h, IDC_LINK_LIC), SW_HIDE);
        ShowWindow(custom, SW_HIDE);
        std::wstring loc = RegInstallLocation();
        if (loc.empty()) loc = DefaultInstallDir();
        SetWindowTextW(path, loc.c_str());
        EnableWindow(path, FALSE);
        ShowWindow(browse, SW_HIDE);
        {
        // 展开「自定义安装」时这里会重设标签，所以升级信息也要带上，否则被覆盖
        std::wstring lab = L"安装目录：";
        if (IsInstalled()) {
          std::wstring iv2 = InstalledVersion();
          lab = L"安装目录（已安装 " + (iv2.empty() ? std::wstring(L"旧版本") : iv2) +
                L"，升级沿用）：";
        }
        SetWindowTextW(GetDlgItem(h, IDC_PATHLABEL), lab.c_str());
      }
        ShowWindow(GetDlgItem(h, IDC_PATHLABEL), SW_SHOW);
        ShowWindow(path, SW_SHOW);
        ShowWindow(del, SW_SHOW);
        ShowWindow(GetDlgItem(h, IDC_SPACE), SW_HIDE);
      } else {
        ShowWindow(del, SW_HIDE);
      }
      if (g_auto) SendMessageW(lic, BM_SETCHECK, BST_CHECKED, 0);
      if (g_expand) {
        ShowWindow(plabel, SW_SHOW);
        ShowWindow(path, SW_SHOW);
        ShowWindow(browse, SW_SHOW);
        SetWindowTextW(custom, L"收起自定义安装");
      }
      UpdateSpaceLabel();
      SetFocus(GetDlgItem(h, IDC_INSTALL));
      if (g_auto) SetTimer(h, 3, 600, nullptr);
      SetTimer(h, 2, 100, nullptr); // 首帧重绘
      return 0;
    }
    case WM_CTLCOLORSTATIC: {
      HDC dc = (HDC)wp;
      HWND c = (HWND)lp;
      int id = GetDlgCtrlID(c);
      if (id == IDC_CLOSE || id == IDC_TITLE) {
        SetTextColor(dc, id == IDC_CLOSE ? kGray : kText);
        SetBkColor(dc, RGB(255, 255, 255));
        return (LRESULT)g_bgWhite;
      }
      if (id == IDC_LINK_LIC || id == IDC_CUSTOM) {
        SetTextColor(dc, kBrand);
        SetBkColor(dc, RGB(255, 255, 255));
        return (LRESULT)g_bgWhite;
      }
      SetTextColor(dc, id == IDC_PGTITLE ? kText : kGray);
      SetBkColor(dc, RGB(255, 255, 255));
      return (LRESULT)g_bgWhite;
    }
    case WM_CTLCOLOREDIT: {
      SetBkColor((HDC)wp, RGB(255, 255, 255));
      return (LRESULT)g_bgWhite;
    }
    case WM_DRAWITEM: {
      DRAWITEMSTRUCT* di = (DRAWITEMSTRUCT*)lp;
      if (di->CtlID == IDC_INSTALL || di->CtlID == IDC_DONE || di->CtlID == IDC_CANCEL ||
          di->CtlID == IDC_UNINSTALL) {
        // 次要按钮（取消 / 卸载）：白底灰字，不抢主按钮视觉
        if (di->CtlID == IDC_CANCEL || di->CtlID == IDC_UNINSTALL) {
          RECT r = di->rcItem;
          FillRect(di->hDC, &r, g_bgWhite);
          SetBkMode(di->hDC, TRANSPARENT);
          SetTextColor(di->hDC, kGray);
          wchar_t t[64] = L"";
          GetWindowTextW(di->hwndItem, t, 64);
          HFONT old = (HFONT)SelectObject(di->hDC, g_fontBig);
          DrawTextW(di->hDC, t, -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
          SelectObject(di->hDC, old);
        } else {
          DrawBrandButton(di);
        }
        return TRUE;
      }
      break;
    }
    case WM_PAINT: {
      PAINTSTRUCT ps;
      HDC dc = BeginPaint(h, &ps);
      RECT cr;
      GetClientRect(h, &cr);
      FillRect(dc, &cr, g_bgWhite);
      // 标题栏底
      RECT bar = {0, 0, cr.right, 42};
      FillRect(dc, &bar, g_bgWhite);
      // 标题栏图标
      if (g_iconBig) DrawIconEx(dc, 16, 8, g_iconBig, 26, 26, 0, nullptr, DI_NORMAL);
      // 分隔线
      RECT line = {0, 42, cr.right, 43};
      HBRUSH lb = CreateSolidBrush(RGB(235, 235, 235));
      FillRect(dc, &line, lb);
      DeleteObject(lb);
      // 品牌区（安装/卸载日志页不画，避免标题压在橙色渐变上）
      if (!g_logPage) PaintHeader(dc, cr.right);
      // 按钮区上方的分隔线（安装/取消那一行上方）
      if (!g_logPage) {
        RECT sep = {34, 302, cr.right - 34, 303};
        HBRUSH sb = CreateSolidBrush(RGB(235, 235, 235));
        FillRect(dc, &sep, sb);
        DeleteObject(sb);
      }
      EndPaint(h, &ps);
      return 0;
    }
    case WM_TIMER:
      if (wp == 1) {
        ReadLogTail();
        if (g_hProc && WaitForSingleObject(g_hProc, 0) == WAIT_OBJECT_0 && g_procExit == STILL_ACTIVE) {
          GetExitCodeProcess(g_hProc, &g_procExit);
          OnFinish(g_procExit);
        }
      } else if (wp == 3) {
        KillTimer(h, 3);
        SendMessageW(h, WM_COMMAND, MAKEWPARAM(IDC_INSTALL, BN_CLICKED), (LPARAM)GetDlgItem(h, IDC_INSTALL));
      } else if (wp == 2) {
        KillTimer(h, 2);
        InvalidateRect(h, nullptr, TRUE);
      }
      return 0;
    case WM_COMMAND: {
      int id = LOWORD(wp);
      if (id == IDC_CLOSE || id == IDC_CANCEL) {
        if (g_installing) {
          if (MessageBoxW(h, L"正在安装/卸载，确定要退出吗？", L"nysrf", MB_YESNO | MB_ICONQUESTION) != IDYES)
            return 0;
        }
        DestroyWindow(h);
        return 0;
      }
      if (id == IDC_LICENSE && HIWORD(wp) == BN_CLICKED && !g_uninstall) {
        HWND lc = GetDlgItem(h, IDC_LICENSE);
        const bool agreed = lc && SendMessageW(lc, BM_GETCHECK, 0, 0) == BST_CHECKED;
        HWND ib = GetDlgItem(h, IDC_INSTALL);
        if (ib) EnableWindow(ib, agreed);
        return 0;
      }
      if (id == IDC_LINK_LIC) {
        MessageBoxW(h,
                    L"nysrf 拼音输入法\r\n\r\n本软件为个人自用输入法，按现状提供；使用风险由使用者承担。\r\n"
                    L"安装会在系统中注册输入法；卸载请运行安装目录下的 uninstall.exe。",
                    L"许可协议", MB_OK | MB_ICONINFORMATION);
        return 0;
      }
      if (id == IDC_CUSTOM) {
        bool vis = IsWindowVisible(GetDlgItem(h, IDC_PATH));
        ShowWindow(GetDlgItem(h, IDC_PATHLABEL), vis ? SW_HIDE : SW_SHOW);
        ShowWindow(GetDlgItem(h, IDC_PATH), vis ? SW_HIDE : SW_SHOW);
        ShowWindow(GetDlgItem(h, IDC_BROWSE), vis ? SW_HIDE : SW_SHOW);
        SetWindowTextW(GetDlgItem(h, IDC_CUSTOM), vis ? L"自定义安装" : L"收起自定义安装");
        RECT r = {34, 222, 160, 244};
        InvalidateRect(h, &r, TRUE);
        return 0;
      }
      if (id == IDC_PATH && HIWORD(wp) == EN_CHANGE) { UpdateSpaceLabel(); return 0; }
      if (id == IDC_BROWSE) {
        BROWSEINFOW bi{};
        bi.hwndOwner = h;
        bi.lpszTitle = L"选择 nysrf 的安装目录";
        bi.ulFlags = BIF_RETURNONLYFSDIRS | BIF_USENEWUI;
        LPITEMIDLIST pidl = SHBrowseForFolderW(&bi);
        if (pidl) {
          wchar_t path[MAX_PATH] = L"";
          if (SHGetPathFromIDListW(pidl, path)) SetWindowTextW(GetDlgItem(h, IDC_PATH), path);
          CoTaskMemFree(pidl);
        }
        return 0;
      }
      if (id == IDC_INSTALL && !g_installing) {
        if (g_preview) { MessageBoxW(h, L"预览模式：不会执行安装。", L"nysrf", MB_OK); return 0; }
        // 升级页：选了「卸载」就走卸载流程
        {
          HWND rbU = GetDlgItem(h, IDC_RB_UNINSTALL);
          if (rbU && SendMessageW(rbU, BM_GETCHECK, 0, 0) == BST_CHECKED) {
            SendMessageW(h, WM_COMMAND, MAKEWPARAM(IDC_UNINSTALL, BN_CLICKED),
                         (LPARAM)GetDlgItem(h, IDC_UNINSTALL));
            return 0;
          }
        }
        if (!g_uninstall) {
          // 已安装同版本：提示“无需重复安装”（参考搜狗）；不同版本继续走覆盖安装
          std::wstring ver = RegString(HKEY_LOCAL_MACHINE,
              L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\nysrf", L"DisplayVersion");
          std::wstring loc = RegString(HKEY_LOCAL_MACHINE,
              L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\nysrf", L"InstallLocation");
          if (!ver.empty() && ver == g_version && !loc.empty() &&
              GetFileAttributesW((loc + L"\\nysrf_server.exe").c_str()) != INVALID_FILE_ATTRIBUTES) {
            std::wstring msg = L"nysrf 拼音输入法 " + g_version + L" 已安装。\n\n"
                                L"当前就是最新版本，无需重复安装。\n"
                                L"如需重装，请点关窗后用「卸载」卸载，再运行本安装包。";
            MessageBoxW(h, msg.c_str(),
              L"nysrf 拼音输入法", MB_OK | MB_ICONINFORMATION);
            return 0;
          }
          HWND lic = GetDlgItem(h, IDC_LICENSE);
          if (!g_noLicense && lic && SendMessageW(lic, BM_GETCHECK, 0, 0) != BST_CHECKED) {
            MessageBoxW(h, L"请先阅读并勾选《许可协议》。", L"nysrf", MB_OK | MB_ICONWARNING);
            return 0;
          }
        }
        wchar_t buf[MAX_PATH * 2] = L"";
        GetWindowTextW(GetDlgItem(h, IDC_PATH), buf, MAX_PATH * 2);
        std::wstring dir = NormalizeDir(buf);
        if (dir.empty()) dir = DefaultInstallDir();
        SwitchToLogPage(dir);
        return 0;
      }
      if (id == IDC_UNINSTALL && !g_installing) {
        // 以卸载模式重新拉起自己（用当前已安装目录）
        wchar_t self[MAX_PATH] = L"";
        GetModuleFileNameW(nullptr, self, MAX_PATH);
        std::wstring loc = RegInstallLocation();
        std::wstring params = L"/uninstall";
        if (!loc.empty()) params = L"/dir:\"" + loc + L"\" " + params;
        HINSTANCE r = ShellExecuteW(nullptr, L"runas", self, params.c_str(), nullptr, SW_SHOWNORMAL);
        if ((INT_PTR)r > 32) DestroyWindow(h);
        return 0;
      }
      if (id == IDC_DONE) {
        DestroyWindow(h);
        return 0;
      }
      break;
    }
    case WM_NCHITTEST: {
      LRESULT r = DefWindowProcW(h, msg, wp, lp);
      if (r == HTCLIENT) {
        POINT pt = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        POINT c = pt;
        ScreenToClient(h, &c);
        if (c.y < 42) {
          HWND close = GetDlgItem(h, IDC_CLOSE);
          RECT rc;
          if (close && GetWindowRect(close, &rc) && !PtInRect(&rc, pt)) return HTCAPTION;
        }
      }
      return r;
    }
    case WM_DESTROY:
      if (g_hProc) CloseHandle(g_hProc);
      PostQuitMessage(0);
      return 0;
  }
  return DefWindowProcW(h, msg, wp, lp);
}

// ---------------- 入口 ----------------
int WINAPI wWinMain(HINSTANCE hi, HINSTANCE, LPWSTR, int) {
  g_hInst = hi;
  // 解析参数
  int argc = 0;
  LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
  if (argv) {
    for (int i = 1; i < argc; ++i) {
      std::wstring a = argv[i];
      if (_wcsicmp(a.c_str(), L"/uninstall") == 0) g_uninstall = true;
      else if (_wcsicmp(a.c_str(), L"/preview") == 0) g_preview = true;
      else if (_wcsicmp(a.c_str(), L"/auto") == 0) g_auto = true;
      else if (_wcsicmp(a.c_str(), L"/expand") == 0) g_expand = true;
      else if (a.rfind(L"/installdir:", 0) == 0) g_preDir = a.substr(12);
      else if (a.rfind(L"/dir:", 0) == 0) g_extractDir = a.substr(5);
    }
    LocalFree(argv);
  }
  if (g_extractDir.empty()) g_extractDir = ExeDir();
  // 版本号来自包内 version.txt（打包时自动递增）
  {
    std::wstring vf = g_extractDir + L"\\version.txt";
    HANDLE f = CreateFileW(vf.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (f != INVALID_HANDLE_VALUE) {
      char buf[64] = {0};
      DWORD got = 0;
      ReadFile(f, buf, sizeof(buf) - 1, &got, nullptr);
      CloseHandle(f);
      std::string sv(buf, got);
      while (!sv.empty() && (sv.back() == '\r' || sv.back() == '\n' || sv.back() == ' ')) sv.pop_back();
      if (!sv.empty()) {
        int n = MultiByteToWideChar(CP_UTF8, 0, sv.c_str(), (int)sv.size(), nullptr, 0);
        std::wstring wv(n, 0);
        MultiByteToWideChar(CP_UTF8, 0, sv.c_str(), (int)sv.size(), &wv[0], n);
        g_version = wv;
      }
    }
  }
  if (!g_preview && !IsElevated()) {
    // 提权重启自己（GUI 进程无控制台，只弹 UAC）
    std::wstring cmd = GetCommandLineW();
    SHELLEXECUTEINFOW sei{};
    sei.cbSize = sizeof(sei);
    sei.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_FLAG_NO_UI;
    sei.lpVerb = L"runas";
    sei.lpFile = L"";  // filled below
    wchar_t self[MAX_PATH] = L"";
    GetModuleFileNameW(nullptr, self, MAX_PATH);
    std::wstring params = cmd;
    if (!params.empty() && params[0] == L'"') {
      size_t e = params.find(L'"', 1);
      if (e != std::wstring::npos) params = params.substr(e + 1);
    } else {
      size_t sp = params.find(L' ');
      if (sp != std::wstring::npos) params = params.substr(sp + 1);
      else params.clear();
    }
    sei.lpFile = self;
    sei.lpParameters = params.empty() ? nullptr : params.c_str();
    sei.nShow = SW_HIDE;
    if (ShellExecuteExW(&sei)) {
      if (sei.hProcess) CloseHandle(sei.hProcess);
      return 0;
    }
    return 0;
  }
  if (g_preview) g_extractDir = ExeDir();

  WNDCLASSEXW wc{};
  wc.cbSize = sizeof(wc);
  wc.style = CS_HREDRAW | CS_VREDRAW;
  wc.lpfnWndProc = WndProc;
  wc.hInstance = hi;
  wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
  wc.hbrBackground = nullptr;
  wc.lpszClassName = L"NysrfInstallerUi";
  wc.hIcon = LoadIconW(hi, MAKEINTRESOURCEW(1));
  RegisterClassExW(&wc);

  int w = 620, hgt = 390;
  int sw = GetSystemMetrics(SM_CXSCREEN), sh = GetSystemMetrics(SM_CYSCREEN);
  HWND hwnd = CreateWindowExW(WS_EX_APPWINDOW, L"NysrfInstallerUi", L"nysrf 拼音输入法", WS_POPUP | WS_CLIPCHILDREN,
                              (sw - w) / 2, (sh - hgt) / 2, w, hgt, nullptr, nullptr, hi, nullptr);
  if (!hwnd) return 1;
  HRGN rgn = CreateRoundRectRgn(0, 0, w + 1, hgt + 1, 16, 16);
  SetWindowRgn(hwnd, rgn, TRUE);
  // 高 DPI 下窗口可能被放大到屏幕外：把窗口钳进工作区
  {
    RECT wa{};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
    RECT wr{};
    GetWindowRect(hwnd, &wr);
    int x = wr.left, y = wr.top;
    if (wr.right > wa.right) x -= (wr.right - wa.right);
    if (wr.bottom > wa.bottom) y -= (wr.bottom - wa.bottom);
    if (x < wa.left) x = wa.left;
    if (y < wa.top) y = wa.top;
    SetWindowPos(hwnd, nullptr, x, y, 0, 0, SWP_NOSIZE | SWP_NOZORDER);
  }
  ShowWindow(hwnd, SW_SHOW);
  UpdateWindow(hwnd);
  // 居中：本进程是 DPI-unaware，屏幕度量（SPI_GETWORKAREA）是物理像素，
  // 而 SetWindowPos 用的是被 DWM 按系统缩放虚拟化后的坐标 —— 要先除以缩放比。
  {
    DWORD dpi = 96, cb = sizeof(dpi);
    if (RegGetValueW(HKEY_CURRENT_USER, L"Control Panel\\Desktop\\WindowMetrics", L"AppliedDPI",
                     RRF_RT_REG_DWORD, nullptr, &dpi, &cb) != ERROR_SUCCESS || dpi < 96)
      dpi = 96;
    double scale = dpi / 96.0;
    // 用整个屏幕（而不是去掉任务栏的工作区）居中，视觉上才是正中间
    int sw = GetSystemMetrics(SM_CXSCREEN);
    int sh = GetSystemMetrics(SM_CYSCREEN);
    int vw = (int)(sw / scale);
    int vh = (int)(sh / scale);
    int x = (vw - w) / 2;
    int y = (vh - hgt) / 2;
    if (x < 0) x = 0;
    if (y < 0) y = 0;
    SetWindowPos(hwnd, HWND_TOP, x, y, 0, 0, SWP_NOSIZE | SWP_NOACTIVATE);
  }

  MSG msg;
  while (GetMessageW(&msg, nullptr, 0, 0)) {
    TranslateMessage(&msg);
    DispatchMessageW(&msg);
  }
  return 0;
}
