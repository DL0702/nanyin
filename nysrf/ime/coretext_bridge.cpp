// coretext_bridge.cpp — 给「不激活 TSF TIP」的宿主（开始菜单搜索 SearchApp、设置等）的后备输入通道。
//
// 为什么需要它：nysrf.dll 在这些进程里已经被加载，但 CTF 从不调用我们的
// Activate/OnKeyDown / OnTestKeyDown（实测日志 0 增长），按键直接穿到应用。
// 既然 DLL 已经在进程内，就自己接管按键：
//   1) 装一个 WH_KEYBOARD_LL 低层键盘钩子（全局，但只在本进程是前台时处理）
//   2) 字母 -> 发给引擎（\\.\pipe\nysrf-ipc，管道 DACL 已允许 AppContainer）
//   3) 空格/数字/回车/退格/Esc -> 选字/上屏/取消
//   4) 上屏用 SendInput + KEYEVENTF_UNICODE 注入（不依赖键盘布局）
//   5) 自绘一个候选小窗
//
// 安全阀：TSF 一旦激活过（g_tsfActivated），后备通道立即停用，避免重复处理按键。
// 真实用户进程（explorer 以外的普通窗口）通常 TSF 会激活，因此不受影响。
// 另外只在本进程是前台进程时才接管，绝不拦截别的程序的按键。

#include <windows.h>
#include <gdiplus.h>
#include <cstdarg>
#include <cstdio>
#include <atomic>
#include <mutex>
#include <string>
#include <vector>

#include "common/ipc.h"
#include "ime/coretext_bridge.h"
#include "ime/pipe_client.h"

// 来自 service.cpp（日志；文件写在 C:\ProgramData\nysrf\ime.log）
void NysrfDbgLog(const wchar_t* what);

extern std::atomic<bool> g_tsfActivated;   // 定义在 service.cpp

namespace {

std::atomic<bool> g_started{false};
std::atomic<bool> g_stopWatchdog{false};
HHOOK g_hook = nullptr;
HINSTANCE g_hInst = nullptr;
DWORD g_tid = 0;
HANDLE g_evt = nullptr;

NysrfPipeClient g_pipe;
std::mutex g_mu;
std::wstring g_comp;
std::vector<std::wstring> g_cands;
int g_sel = 0;
int g_page = 0;    // 当前页码（0 基）
int g_pages = 1;   // 总页数

HWND g_wnd = nullptr;
HWND g_owner = nullptr;  // 宿主窗口（开始菜单的窗口）：owned window 会压在它上面
const wchar_t* kCandClass = L"nysrf_bridge_cand";
int g_caretX = 100, g_caretY = 100;

// ---------- 候选窗 ----------
// ---------------- 轻量主题加载（与桌面候选窗共用 themes/*.theme） ----------------
// 为什么在这里另写一份：bridge 在 DLL 里，不能直接链 server 侧的 Theme 实现；
// 这里只需要 [window] 和 [candidate] 两节的少量键，解析成本极低。
struct BridgeTheme {
  COLORREF bg1 = RGB(255, 255, 255);
  COLORREF bg2 = RGB(238, 244, 253);
  bool   gradient = false;
  std::wstring bgImage;   // 皮肤背景图绝对路径（可空）
  COLORREF border = RGB(199, 217, 242);
  COLORREF compColor = RGB(43, 92, 184);
  COLORREF candColor = RGB(47, 53, 64);
  COLORREF firstColor = RGB(47, 111, 228);
  COLORREF numberColor = RGB(138, 151, 168);
  COLORREF selectBg = RGB(232, 241, 254);
  int radius = 12;
  int candSize = 14;
  int firstSize = 16;
  int compSize = 15;
  bool loaded = false;
};

static BridgeTheme g_bt;
// 透明色键用的"魔法色"（画布外的区域填它，系统会抠成透明）
static const COLORREF kTransColor = RGB(255, 0, 255);
// 最近一次组合活动时刻（GetTickCount）。用于超时自动清理残留状态。
static DWORD g_lastActivity = 0;

// 诊断日志：NYSRF_LOG=1 或存在 C:\ProgramData\nysrf\enable-log 时才写
static void BridgeLog(const wchar_t* fmt, ...) {
  static int s_on = -1;
  if (s_on < 0) {
    s_on = 0;
    wchar_t v[8] = {0};
    if (GetEnvironmentVariableW(L"NYSRF_LOG", v, 8) > 0 && v[0] == L'1') s_on = 1;
    else if (GetFileAttributesW(L"C:\\ProgramData\\nysrf\\enable-log") !=
             INVALID_FILE_ATTRIBUTES)
      s_on = 1;
  }
  if (!s_on) return;
  wchar_t buf[1024];
  va_list ap;
  va_start(ap, fmt);
  _vsnwprintf_s(buf, _TRUNCATE, fmt, ap);
  va_end(ap);
  // 日志同时写两个地方：
  //   %LOCALAPPDATA%\nysrf\bridge.log  —— 普通进程（explorer/记事本）能写
  //   C:\ProgramData\nysrf\bridge.log  —— AppContainer（SearchApp）也能写
  //     （安装时已给 ALL APPLICATION PACKAGES 修改权限）
  // 只写 LOCALAPPDATA 的话，SearchApp 那份永远看不到，排查变成瞎猜。
  auto writeOne = [&](const wchar_t* p) {
    FILE* f = _wfopen(p, L"ab");
    if (!f) return;
    fwprintf(f, L"[pid=%lu] %s\n", (unsigned long)GetCurrentProcessId(), buf);
    fclose(f);
  };
  wchar_t lp[MAX_PATH] = {0};
  if (GetEnvironmentVariableW(L"LOCALAPPDATA", lp, MAX_PATH) > 0 && lp[0]) {
    std::wstring dir = std::wstring(lp) + L"\\nysrf";
    CreateDirectoryW(dir.c_str(), nullptr);
    writeOne((dir + L"\\bridge.log").c_str());
  }
  writeOne(L"C:\\ProgramData\\nysrf\\bridge.log");
}

static bool ParseHex(LPCWSTR v, COLORREF* out) {
  if (!v || !out) return false;
  while (*v == L' ' || *v == L'\t') ++v;
  if (*v != L'#') return false;
  ++v;
  wchar_t buf[16] = {0};
  int n = 0;
  while (v[n] && n < 15 && iswxdigit(v[n])) { buf[n] = v[n]; ++n; }
  buf[n] = 0;
  if (n == 6) {
    unsigned r = 0, g = 0, b = 0;
    if (swscanf_s(buf, L"%2x%2x%2x", &r, &g, &b) == 3) {
      *out = RGB(r, g, b);
      return true;
    }
  }
  return false;
}

// 找到安装目录（优先注册表 InstallLocation，退回 exe 同目录/常见路径）
static std::wstring ThemeDir() {
  // 【关键】优先用 ProgramData 下的主题副本。
  // 原因：开始菜单的搜索框跑在 AppContainer 沙箱里，读不到 D:\nysrf\themes
  // （安装目录可能不在允许列表里），导致主题加载失败、候选窗只能显示白底。
  // 安装程序会把 themes 复制到 C:\ProgramData\nysrf\themes（Everyone 可读）。
  {
    wchar_t pd[MAX_PATH] = {0};
    DWORD n = GetEnvironmentVariableW(L"ProgramData", pd, MAX_PATH);
    if (n > 0 && pd[0]) {
      std::wstring cand = std::wstring(pd) + L"\\nysrf\\themes";
      if (GetFileAttributesW(cand.c_str()) != INVALID_FILE_ATTRIBUTES) return cand;
    }
  }
  wchar_t buf[MAX_PATH] = {0};
  DWORD sz = sizeof(buf) - sizeof(wchar_t);
  HKEY k = nullptr;
  if (RegOpenKeyExW(HKEY_LOCAL_MACHINE,
                    L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\nysrf",
                    0, KEY_READ | KEY_WOW64_64KEY, &k) == ERROR_SUCCESS) {
    if (RegQueryValueExW(k, L"InstallLocation", nullptr, nullptr, (LPBYTE)buf, &sz) != ERROR_SUCCESS)
      buf[0] = 0;
    RegCloseKey(k);
  }
  std::wstring base = buf[0] ? buf : L"D:\\nysrf";
  return base + L"\\themes";
}

// 当前主题：HKCU\Software\nysrf\theme 存的是**字符串**（主题文件名，如 "41-skin-01"），
// 不是数字。原来按 DWORD 读，永远读不到，只能退回第一套（用户反馈搜索框没皮肤）。
static std::wstring ThemeWanted() {
  // 【必须优先读文件】开始菜单的搜索框跑在 AppContainer 沙箱里，
  // HKCU 是包虚拟化后的注册表，读不到用户设的 theme。
  // 引擎会把当前主题名写到 C:\ProgramData\nysrf\theme.txt，这里读它。
  {
    wchar_t pd[MAX_PATH] = {0};
    if (GetEnvironmentVariableW(L"ProgramData", pd, MAX_PATH) > 0 && pd[0]) {
      std::wstring tf = std::wstring(pd) + L"\\nysrf\\theme.txt";
      FILE* ff = _wfopen(tf.c_str(), L"rb");
      if (ff) {
        char lb[128] = {0};
        if (fgets(lb, sizeof(lb), ff)) {
          char* nl = strpbrk(lb, "\r\n");
          if (nl) *nl = 0;
          wchar_t wb[128] = {0};
          MultiByteToWideChar(CP_UTF8, 0, lb, -1, wb, 128);
          fclose(ff);
          if (wb[0]) return std::wstring(wb);
        } else {
          fclose(ff);
        }
      }
    }
  }
  wchar_t buf[128] = {0};
  DWORD sz = sizeof(buf) - sizeof(wchar_t);
  HKEY k = nullptr;
  if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\nysrf", 0, KEY_READ, &k) == ERROR_SUCCESS) {
    if (RegQueryValueExW(k, L"theme", nullptr, nullptr, (LPBYTE)buf, &sz) != ERROR_SUCCESS)
      buf[0] = 0;
    RegCloseKey(k);
  }
  return std::wstring(buf);
}

static void LoadBridgeTheme() {
  if (g_bt.loaded) return;
  // 注意：只在**成功**时才置 loaded=true。原来一进来就置 true，
  // 首次（窗口创建、无候选时）若失败就永久锁死，bgImage 永远为空。
  // （先释放锁，成功时在函数末尾再置）
  const std::wstring dir = ThemeDir();
  // 【关键】不要用 FindFirstFileW 枚举目录：开始菜单的搜索框跑在 AppContainer
  // 沙箱里，目录枚举会直接失败（返回 INVALID_HANDLE_VALUE），于是主题永远加载
  // 不到、bgImage 永远是空 —— 这就是"搜索框候选窗没有插画背景"的根因。
  // 改成：直接从注册表拿主题名，拼出唯一路径，用 GetFileAttributesW 判断存在。
  const std::wstring want = ThemeWanted();
  // 探针：把各个候选路径的可访问性写进日志，确认沙箱到底能读哪里
  {
    wchar_t pd[MAX_PATH] = {0};
    GetEnvironmentVariableW(L"ProgramData", pd, MAX_PATH);
    std::wstring p1 = std::wstring(pd) + L"\\nysrf\\themes\\41-skin-01.theme";
    std::wstring p2 = L"D:\\nysrf\\themes\\41-skin-01.theme";
    std::wstring p3 = std::wstring(pd) + L"\\nysrf\\themes\\img\\skin-01.jpg";
    std::wstring p4 = std::wstring(pd) + L"\\nysrf\\themes";
    BridgeLog(L"[probe] dir=%s want=%s | pdTheme=%d | dTheme=%d | pdImg=%d | pdDir=%d",
              dir.c_str(), want.c_str(),
              GetFileAttributesW(p1.c_str()) != INVALID_FILE_ATTRIBUTES ? 1 : 0,
              GetFileAttributesW(p2.c_str()) != INVALID_FILE_ATTRIBUTES ? 1 : 0,
              GetFileAttributesW(p3.c_str()) != INVALID_FILE_ATTRIBUTES ? 1 : 0,
              GetFileAttributesW(p4.c_str()) != INVALID_FILE_ATTRIBUTES ? 1 : 0);
  }
  std::wstring picked;
  if (!want.empty()) {
    const std::wstring p = dir + L"\\" + want + L".theme";
    if (GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES) picked = want + L".theme";
  }
  // 兜底：还不行就尝试几套已知主题名（同样只做文件存在性检查，不枚举）
  if (picked.empty()) {
    static const wchar_t* kFallbacks[] = {L"01-classic-blue", L"05-qingzhu"};
    for (const wchar_t* fb : kFallbacks) {
      const std::wstring p = dir + L"\\" + fb + L".theme";
      if (GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES) {
        picked = std::wstring(fb) + L".theme";
        break;
      }
    }
  }
  if (picked.empty()) {
    BridgeLog(L"[theme] no theme file found, dir=%s want=%s", dir.c_str(), want.c_str());
    return;
  }

  FILE* f = _wfopen((dir + L"\\" + picked).c_str(), L"rb");
  if (!f) {
    // AppContainer 里可能连主题文件都打不开（沙箱重定向）。这里退回内置配色，
    // 至少不会是一块纯白；同时记日志便于确认。
    BridgeLog(L"[theme] open FAILED: %s", (dir + L"\\" + picked).c_str());
    g_bt.bg1 = RGB(236, 244, 253);
    g_bt.bg2 = RGB(214, 232, 250);
    g_bt.gradient = true;
    g_bt.border = RGB(186, 212, 240);
    g_bt.compColor = RGB(43, 92, 184);
    g_bt.firstColor = RGB(47, 111, 228);
    g_bt.candColor = RGB(47, 53, 64);
    g_bt.numberColor = RGB(138, 151, 168);
    g_bt.selectBg = RGB(216, 233, 252);
    g_bt.radius = 12;
    return;
  }
  char line[512];
  char sec[64] = {0};
  while (fgets(line, sizeof(line), f)) {
    char* nl = strpbrk(line, "\r\n");
    if (nl) *nl = 0;
    if (line[0] == '[') {
      sscanf_s(line, "[%63[^]]]", sec, (unsigned)sizeof(sec));
      continue;
    }
    char* eq = strchr(line, '=');
    if (!eq) continue;
    *eq = 0;
    const char* key = line;
    const char* val = eq + 1;
    wchar_t wval[256] = {0};
    MultiByteToWideChar(CP_UTF8, 0, val, -1, wval, 256);
    if (strcmp(sec, "window") == 0) {
      if (strcmp(key, "border") == 0) ParseHex(wval, &g_bt.border);
      else if (strcmp(key, "bgImage") == 0) {
        // 形如 img\glass.jpg；转成 <themes>\img\glass.jpg 绝对路径
        std::wstring rel(wval);
        for (auto& ch : rel) if (ch == L'/') ch = L'\\';
        g_bt.bgImage = dir + L"\\" + rel;
      }
      else if (strcmp(key, "radius") == 0) g_bt.radius = atoi(val);
      else if (strcmp(key, "bg") == 0) {
        // gradient(#a,#b,180) 或纯色 #a
        const char* c1 = strchr(val, '#');
        if (c1) {
          wchar_t h1[16] = {0};
          MultiByteToWideChar(CP_UTF8, 0, c1, 7, h1, 16);
          if (ParseHex(h1, &g_bt.bg1)) {
            const char* c2 = strchr(c1 + 1, '#');
            if (c2) {
              wchar_t h2[16] = {0};
              MultiByteToWideChar(CP_UTF8, 0, c2, 7, h2, 16);
              if (ParseHex(h2, &g_bt.bg2)) g_bt.gradient = true;
            }
          }
        }
      }
    } else if (strcmp(sec, "composition") == 0) {
      if (strcmp(key, "color") == 0) ParseHex(wval, &g_bt.compColor);
      else if (strcmp(key, "size") == 0) g_bt.compSize = atoi(val);
    } else if (strcmp(sec, "candidate") == 0) {
      if (strcmp(key, "color") == 0) ParseHex(wval, &g_bt.candColor);
      else if (strcmp(key, "firstColor") == 0) ParseHex(wval, &g_bt.firstColor);
      else if (strcmp(key, "numberColor") == 0) ParseHex(wval, &g_bt.numberColor);
      else if (strcmp(key, "size") == 0) g_bt.candSize = atoi(val);
      else if (strcmp(key, "firstSize") == 0) g_bt.firstSize = atoi(val);
    }
  }
  fclose(f);
  BridgeLog(L"[theme] dir=%s picked=%s want=%s bgImage=%s gradient=%d",
            dir.c_str(), picked.c_str(), want.c_str(), g_bt.bgImage.c_str(),
            g_bt.gradient ? 1 : 0);
}


// ---------------- 皮肤背景图（GDI+） ----------------
static ULONG_PTR g_gdiToken = 0;
static bool EnsureGdiplus() {
  if (g_gdiToken) return true;
  Gdiplus::GdiplusStartupInput in;
  return Gdiplus::GdiplusStartup(&g_gdiToken, &in, nullptr) == Gdiplus::Ok;
}

// 在 (0,0,w,h) 的圆角区域里铺满背景图，再叠一层淡白蒙版保证文字可读。
// 与桌面候选窗的插画皮肤观感一致（那边是 D2D，这里用 GDI+）。
// 【GDI 版】用 LoadImage + StretchBlt 绘制皮肤背景。
// 为什么不用 GDI+：开始菜单的搜索框跑在 AppContainer 沙箱里，GDI+ 的
// Image::FromFile 在那种进程里读 JPG 经常失败（日志显示 status=0 也画不出来）。
// 这里改读预先生成的 BMP（安装时从 img\*.jpg 转换到 imgbmp\*.bmp），
// 纯 GDI 调用，不依赖 GDI+ 也不依赖图片解码器。
static bool DrawThemeImageGdi(HDC dc, int w, int h, int radius, const std::wstring& path) {
  // path 形如 ...\themes\img\skin-01.jpg -> ...\themes\imgbmp\skin-01.bmp
  std::wstring bmp = path;
  const size_t pos = bmp.find_last_of(L'.');
  if (pos != std::wstring::npos) bmp = bmp.substr(0, pos);
  static const wchar_t kImgSeg[] = L"img";
  static const wchar_t kImgBmpSeg[] = L"imgbmp";
  const size_t ip = bmp.find(kImgSeg);
  if (ip != std::wstring::npos) bmp = bmp.substr(0, ip) + kImgBmpSeg + bmp.substr(ip + 3);
  bmp += L".bmp";

  HBITMAP hbm = (HBITMAP)LoadImageW(nullptr, bmp.c_str(), IMAGE_BITMAP, 0, 0,
                                    LR_LOADFROMFILE | LR_CREATEDIBSECTION);
  if (!hbm) return false;
  HDC mdc = CreateCompatibleDC(dc);
  if (!mdc) { DeleteObject(hbm); return false; }
  HGDIOBJ old = SelectObject(mdc, hbm);
  BITMAP bm{};
  GetObject(hbm, sizeof(bm), &bm);
  if (bm.bmWidth > 0 && bm.bmHeight > 0 && w > 0 && h > 0) {
    // cover：取较大缩放比，居中
    const float sx = (float)w / (float)bm.bmWidth;
    const float sy = (float)h / (float)bm.bmHeight;
    const float sc = (sx > sy) ? sx : sy;
    const int dw = (int)(bm.bmWidth * sc + 0.5f);
    const int dh = (int)(bm.bmHeight * sc + 0.5f);
    const int dx = (w - dw) / 2;
    const int dy = (h - dh) / 2;
    SetStretchBltMode(dc, HALFTONE);
    SetBrushOrgEx(dc, 0, 0, nullptr);
    StretchBlt(dc, dx, dy, dw, dh, mdc, 0, 0, bm.bmWidth, bm.bmHeight, SRCCOPY);
  }
  SelectObject(mdc, old);
  DeleteObject(hbm);
  DeleteDC(mdc);
  return true;
}

static bool DrawThemeImage(HDC dc, int w, int h, int radius, const std::wstring& path) {
  if (path.empty() || w <= 0 || h <= 0) return false;
  if (!EnsureGdiplus()) return false;
  Gdiplus::Image img(path.c_str());
  BridgeLog(L"[img] load path=%s status=%d size=%dx%d",
            path.c_str(), (int)img.GetLastStatus(), (int)img.GetWidth(), (int)img.GetHeight());
  if (img.GetLastStatus() != Gdiplus::Ok) return false;

  // 【关键】不能直接把 GDI+ 画在窗口 DC 上（分层窗口 + GDI 混合时会丢失）。
  // 先画到内存 DC，再 BitBlt 到窗口 DC —— 这样一定可见。
  HDC memDC = CreateCompatibleDC(dc);
  BridgeLog(L"[img] DrawThemeImage enter w=%d h=%d memDC=%p", w, h, (void*)memDC);
  if (!memDC) return false;
  HBITMAP memBmp = CreateCompatibleBitmap(dc, w, h);
  if (!memBmp) { DeleteDC(memDC); return false; }
  HGDIOBJ oldBmp = SelectObject(memDC, memBmp);
  // 先铺底色，避免透明像素
  RECT fill{0, 0, w, h};
  HBRUSH bgBr = CreateSolidBrush(g_bt.bg1);
  FillRect(memDC, &fill, bgBr);
  DeleteObject(bgBr);

  Gdiplus::Graphics gfx(memDC);
  gfx.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
  gfx.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
  gfx.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHighQuality);

  // 【不要用 GDI+ 的 GraphicsPath 做圆角裁剪】
  // 原来用 AddArc + CloseFigure 构造路径再 SetClip，但路径没有 StartFigure，
  // 结果裁剪区域为空 —— 图片"加载成功但一点也画不出来"（日志 status=0 却看不到皮肤）。
  // 圆角已经由调用方的 GDI region（SelectObject(dc, rgn)）保证了，这里不要再裁。
  (void)radius;

  // 等比铺满（cover）：取较大的缩放比，居中裁剪
  const float sx = (float)w / (float)img.GetWidth();
  const float sy = (float)h / (float)img.GetHeight();
  const float sc = (sx > sy) ? sx : sy;
  const float dw = img.GetWidth() * sc;
  const float dh = img.GetHeight() * sc;
  gfx.DrawImage(&img, Gdiplus::RectF((w - dw) * 0.5f, (h - dh) * 0.5f, dw, dh));

  // 淡白蒙版：皮肤图通常偏花，压一层 25% 白让文字清楚
  Gdiplus::SolidBrush veil(Gdiplus::Color(64, 255, 255, 255));
  gfx.FillRectangle(&veil, 0, 0, w, h);
  gfx.ResetClip();
  gfx.Flush();

  // 内存 DC 内容搬到窗口 DC
  BOOL bb = BitBlt(dc, 0, 0, w, h, memDC, 0, 0, SRCCOPY);
  BridgeLog(L"[img] BitBlt=%d err=%lu", bb ? 1 : 0, (unsigned long)GetLastError());
  SelectObject(memDC, oldBmp);
  DeleteObject(memBmp);
  DeleteDC(memDC);
  return true;
}

void DrawCandidates(HDC dc, int w, int h) {
  // 先把整块填成透明键色，圆角以外的地方由系统抠掉
  {
    RECT all{0, 0, w, h};
    HBRUSH tb = CreateSolidBrush(kTransColor);
    FillRect(dc, &all, tb);
    DeleteObject(tb);
  }
  BridgeLog(L"[draw] enter w=%d h=%d bgImage=%s comp=%s cands=%d", w, h,
            g_bt.bgImage.c_str(), g_comp.c_str(), (int)g_cands.size());
  LoadBridgeTheme();
  // 背景：渐变（逐行插值）或纯色，圆角裁剪。与桌面候选窗共用 themes/*.theme。
  {
    HRGN rgn = CreateRoundRectRgn(0, 0, w + 1, h + 1, g_bt.radius * 2, g_bt.radius * 2);
    HRGN saved = (HRGN)SelectObject(dc, rgn);
    // 有皮肤背景图优先画图（插图类主题），否则退回渐变/纯色
    bool imgDrawn = false;
    if (!g_bt.bgImage.empty()) {
      imgDrawn = DrawThemeImageGdi(dc, w, h, g_bt.radius, g_bt.bgImage);
      BridgeLog(L"[img] gdi=%d path=%s", imgDrawn ? 1 : 0, g_bt.bgImage.c_str());
      if (!imgDrawn) imgDrawn = DrawThemeImage(dc, w, h, g_bt.radius, g_bt.bgImage);
    }
    // 【BUGFIX】原来写成 if (!imgDrawn && gradient) {...} else {...}，
    // 图片画成功后条件为 false，就走进 else 用纯色把图片整块盖掉 ——
    // 这正是切了插画主题搜索框还是没皮肤的原因。改成先判 imgDrawn。
    if (!imgDrawn) {
      if (g_bt.gradient) {
        for (int y = 0; y < h; ++y) {
          const float t = (h > 1) ? (float)y / (float)(h - 1) : 0.f;
          const int r = (int)(GetRValue(g_bt.bg1) * (1 - t) + GetRValue(g_bt.bg2) * t);
          const int g = (int)(GetGValue(g_bt.bg1) * (1 - t) + GetGValue(g_bt.bg2) * t);
          const int b = (int)(GetBValue(g_bt.bg1) * (1 - t) + GetBValue(g_bt.bg2) * t);
          RECT lr{0, y, w, y + 1};
          HBRUSH br = CreateSolidBrush(RGB(r, g, b));
          FillRect(dc, &lr, br);
          DeleteObject(br);
        }
      } else {
        RECT rc{0, 0, w, h};
        HBRUSH bg = CreateSolidBrush(g_bt.bg1);
        FillRect(dc, &rc, bg);
        DeleteObject(bg);
      }
    }
    SelectObject(dc, saved);
    DeleteObject(rgn);
    // 圆角边框
    HPEN pen = CreatePen(PS_SOLID, 1, g_bt.border);
    HGDIOBJ op = SelectObject(dc, pen);
    HGDIOBJ ob = SelectObject(dc, GetStockObject(NULL_BRUSH));
    RoundRect(dc, 0, 0, w, h, g_bt.radius * 2, g_bt.radius * 2);
    SelectObject(dc, op);
    SelectObject(dc, ob);
    DeleteObject(pen);
  }

  SetBkMode(dc, TRANSPARENT);

  // ---- NY 品牌标志：圆角小方块 + 白字 NY ----
  {
    const int bx = 10, by = 8, bs = 22;
    HRGN br = CreateRoundRectRgn(bx, by, bx + bs, by + bs, 8, 8);
    HBRUSH bb = CreateSolidBrush(RGB(0, 148, 108));
    FillRgn(dc, br, bb);
    DeleteObject(bb);
    DeleteObject(br);
    HFONT fl = CreateFontW((int)(bs * 0.62f), 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE,
                           DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                           CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Segoe UI");
    HGDIOBJ ofl = SelectObject(dc, fl);
    SetTextColor(dc, RGB(255, 255, 255));
    RECT lr{bx, by - 1, bx + bs, by + bs};
    DrawTextW(dc, L"NY", -1, &lr, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    SelectObject(dc, ofl);
    DeleteObject(fl);
  }

  HFONT fc = CreateFontW(g_bt.compSize, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                         OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                         DEFAULT_PITCH, L"Microsoft YaHei UI");
  HGDIOBJ of0 = SelectObject(dc, fc);
  SetTextColor(dc, g_bt.compColor);
  TextOutW(dc, 40, 9, g_comp.c_str(), (int)g_comp.size());
  SelectObject(dc, of0);
  DeleteObject(fc);

  // 候选：序号用 numberColor，首选用 firstColor 且字号更大，其余 candColor
  int x = 12;
  const int y = 32;
  // 【间距】序号与文字之间必须留够空隙。原来 numGap=3 太窄，
  // 「8 哥哥」这类 8 和哥哥会糊在一起（用户截图实测）。
  // 改成固定序号列宽：先按该字号量出最宽数字的宽度，文字从列末 + 7px 开始，
  // 这样各项序号列对齐，也不会重叠。
  const int numGap = 7;
  for (int i = 0; i < (int)g_cands.size() && i < 9; ++i) {
    const bool first = (i == 0);
    const int fsz = first ? g_bt.firstSize : g_bt.candSize;
    HFONT fn = CreateFontW((int)(fsz * 0.78f), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                           DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                           CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Microsoft YaHei UI");
    HFONT fw = CreateFontW(fsz, 0, 0, 0, first ? FW_SEMIBOLD : FW_NORMAL, FALSE, FALSE, FALSE,
                           DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                           CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Microsoft YaHei UI");
    const std::wstring num = std::to_wstring(i + 1);
    SIZE sn{}, sw{};
    HGDIOBJ tmp = SelectObject(dc, fn);
    GetTextExtentPoint32W(dc, num.c_str(), (int)num.size(), &sn);
    // 用最宽的数字（9）确定序号列宽，保证 1~9 各项对齐且不与文字重叠
    SIZE sMax{};
    GetTextExtentPoint32W(dc, L"9", 1, &sMax);
    if (sMax.cx > sn.cx) sn.cx = sMax.cx;
    SelectObject(dc, fw);
    GetTextExtentPoint32W(dc, g_cands[i].c_str(), (int)g_cands[i].size(), &sw);

    const int itemW = sn.cx + numGap + sw.cx;
    const int itemH = (sw.cy > sn.cy ? sw.cy : sn.cy);
    if (i == g_sel) {
      RECT hr{x - 5, y - 3, x + itemW + 6, y + itemH + 5};
      HRGN rr = CreateRoundRectRgn(hr.left, hr.top, hr.right, hr.bottom, 8, 8);
      HBRUSH hb = CreateSolidBrush(g_bt.selectBg);
      FillRgn(dc, rr, hb);
      DeleteObject(hb);
      DeleteObject(rr);
    }
    SelectObject(dc, fn);
    SetTextColor(dc, g_bt.numberColor);
    TextOutW(dc, x, y + (itemH - sn.cy), num.c_str(), (int)num.size());
    SelectObject(dc, fw);
    SetTextColor(dc, first ? g_bt.firstColor : g_bt.candColor);
    TextOutW(dc, x + sn.cx + numGap, y + (itemH - sw.cy), g_cands[i].c_str(),
             (int)g_cands[i].size());
    DeleteObject(fn);
    DeleteObject(fw);
    x += itemW + 16;
    if (x > w - 30) break;
  }

  // ---- 页码 + 翻页提示：第 N/M 页 ←→ 翻页 ----
  if (h > 24) {
    HFONT fp = CreateFontW(12, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                           OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                           DEFAULT_PITCH, L"Microsoft YaHei UI");
    HGDIOBJ ofp = SelectObject(dc, fp);
    SetTextColor(dc, g_bt.numberColor);
    wchar_t pgbuf[96];
    if (g_pages > 1)
      wsprintfW(pgbuf, L"第 %d/%d 页  ←→ 翻页", g_page + 1, g_pages);
    else
      wsprintfW(pgbuf, L"第 %d/%d 页", g_page + 1, g_pages);
    TextOutW(dc, 12, h - 20, pgbuf, (int)wcslen(pgbuf));
    SelectObject(dc, ofp);
    DeleteObject(fp);
  }
}

LRESULT CALLBACK CandProc(HWND h, UINT m, WPARAM w, LPARAM l) {
  // 【关键】窗口尺寸变化（SetWindowPos）后必须重新绘制，否则里面还是创建时
  // 10x10 画的那一帧，放大后就是白底（bridge.log 里只有 [paint] w=10 h=10 的根因）。
  // 不依赖调用方是否补 InvalidateRect —— WM_SIZE 一定会来。
  if (m == WM_SIZE) {
    InvalidateRect(h, nullptr, TRUE);
    RedrawWindow(h, nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW | RDW_ALLCHILDREN);
    return 0;
  }
  // 自绘窗口不要系统擦背景，避免闪烁和白色底
  if (m == WM_ERASEBKGND) return 1;
  if (m == WM_PAINT) {
    PAINTSTRUCT ps;
    HDC dc = BeginPaint(h, &ps);
    RECT r;
    GetClientRect(h, &r);
    BridgeLog(L"[paint] w=%d h=%d comp=%s cands=%d theme=%s", r.right, r.bottom,
              g_comp.c_str(), (int)g_cands.size(), g_bt.bgImage.c_str());
    DrawCandidates(dc, r.right, r.bottom);
    EndPaint(h, &ps);
    return 0;
  }
  return DefWindowProcW(h, m, w, l);
}

void EnsureWnd(HWND owner, int w = 10, int h = 10) {
  // 【只建一次，永不重建】窗口在首次显示时以搜索框窗口为 owner 创建，
  // 之后一直复用。用户明确要求：不要新建候选窗，把已有的显示好就行。
  // 重建会丢掉 z-band 关系、还会留下孤儿窗口（之前出现两个候选窗的原因）。
  if (g_wnd && IsWindow(g_wnd)) return;
  if (g_wnd) g_wnd = nullptr;   // 句柄已失效，允许重建一次
  g_owner = owner;
  WNDCLASSEXW wc{};
  wc.cbSize = sizeof(wc);
  wc.lpfnWndProc = CandProc;
  wc.hInstance = g_hInst;
  wc.lpszClassName = kCandClass;
  wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
  RegisterClassExW(&wc);
  // 关键：把开始菜单/搜索框的窗口设为 owner。owned window 永远压在 owner 上面，
  // 这是 MS IME 文档里的 Owned window 要求，也是「面板内原位」的关键。
  // 【关键】创建时就用最终尺寸。原来固定 10x10，第一帧 WM_PAINT 以 10x10 绘制，
  // 之后窗口被放大却没有新的 WM_PAINT —— 背景图只画在 10x10 画布上，
  // 放大后看到的就是白底（bridge.log 只有 [paint] w=10 h=10 的根因）。
  g_wnd = CreateWindowExW(WS_EX_LAYERED | WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
                          kCandClass, L"", WS_POPUP, 0, 0, w, h, owner, nullptr, g_hInst,
                          nullptr);
  // 【必须】WS_EX_LAYERED 窗口在第一次 SetLayeredWindowAttributes / UpdateLayeredWindow
  // 之前**完全不显示**（文档明确）。此前一直漏掉这一句，WM_PAINT 画得再好也是
  // 100% 透明 —— 搜索框"打了字什么都不出现"的根因之一。
  if (g_wnd) {
    // 【透明色键】分层窗口只用 LWA_ALPHA 时，圆角外的区域会显示成黑色，
    // 用户看到候选窗上下有黑条（截图实测）。这里用一个魔法色当透明键，
    // 绘制时先把整块填成该色，圆角区域再覆盖上去。
    SetLayeredWindowAttributes(g_wnd, kTransColor, 255, LWA_ALPHA | LWA_COLORKEY);
    RECT rc{};
    GetWindowRect(g_wnd, &rc);
    BridgeLog(L"[ensure] created %dx%d owner=%p", (int)(rc.right - rc.left),
              (int)(rc.bottom - rc.top), (void*)owner);
  }
}

void Repaint() {
  BridgeLog(L"[repaint] enter comp=%s cands=%d wnd=%p", g_comp.c_str(), (int)g_cands.size(), (void*)g_wnd);
  HWND owner = GetForegroundWindow();
  if (owner) {
    DWORD ownerPid = 0;
    GetWindowThreadProcessId(owner, &ownerPid);
    if (ownerPid == GetCurrentProcessId()) {
      // 本进程前台：普通应用的编辑窗不能当 owner；但 CoreWindow 宿主（开始菜单/
      // 搜索框）前台就是那个 CoreWindow —— 它恰恰是必须的 owner，清掉就变成
      // 无主窗口，压不过开始菜单的 z-band（候选窗被面板盖住 = 看不见）。
      wchar_t cls[128] = L"";
      if (!GetClassNameW(owner, cls, 128) ||
          !wcsstr(cls, L"Windows.UI.Core.CoreWindow"))
        owner = nullptr;
    } else if (owner == GetShellWindow()) {
      owner = nullptr;
    }
  }
  // 先用屏幕 DC 量出所需宽度（窗口还不存在时也能量），再按该尺寸创建
  int need0 = 80;
  {
    HDC sdc = GetDC(nullptr);
    if (sdc) {
      HFONT f = CreateFontW(19, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                            OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                            DEFAULT_PITCH, L"Microsoft YaHei UI");
      HGDIOBJ of = SelectObject(sdc, f);
      need0 += 20;
      for (int i = 0; i < (int)g_cands.size() && i < 9; ++i) {
        std::wstring item = std::to_wstring(i + 1) + L"." + g_cands[i];
        SIZE sz{};
        GetTextExtentPoint32W(sdc, item.c_str(), (int)item.size(), &sz);
        need0 += sz.cx + 18;
      }
      SelectObject(sdc, of);
      DeleteObject(f);
      ReleaseDC(nullptr, sdc);
    }
  }
  if (need0 < 260) need0 = 260;
  if (need0 > 1000) need0 = 1000;
  EnsureWnd(owner, need0, 100);
  if (!g_wnd) return;
  // 【必须】EnsureWnd 刚创建窗口时是 10x10，若此时就 WM_PAINT 会把背景图画在
  // 10x10 的画布上；等 SetWindowPos 放大后若不再重绘，看到的就是白底
  // （bridge.log 里只有 [paint] w=10 h=10 就是这个原因）。
  // 这里先把窗口撑到最终尺寸，再让后面的绘制一次到位。
  BridgeLog(L"[repaint] after ensure comp=%s cands=%d", g_comp.c_str(), (int)g_cands.size());
  if (g_comp.empty()) {
    ShowWindow(g_wnd, SW_HIDE);
    return;
  }
  int need = 80;
  {
    HDC dc = GetDC(g_wnd);
    HFONT f = CreateFontW(19, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                          OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                          DEFAULT_PITCH, L"Microsoft YaHei UI");
    HGDIOBJ of = SelectObject(dc, f);
    for (int i = 0; i < (int)g_cands.size() && i < 9; ++i) {
      std::wstring item = std::to_wstring(i + 1) + L"." + g_cands[i];
      SIZE sz{};
      GetTextExtentPoint32W(dc, item.c_str(), (int)item.size(), &sz);
      need += sz.cx + 18;
    }
    SelectObject(dc, of);
    DeleteObject(f);
    ReleaseDC(g_wnd, dc);
  }
  if (need < 260) need = 260;
  if (need > 1000) need = 1000;
  BridgeLog(L"[repaint] sizing to %dx80 at (%d,%d)", need, g_caretX, g_caretY);
  SetWindowPos(g_wnd, HWND_TOPMOST, g_caretX, g_caretY, need, 100,
               SWP_NOACTIVATE | SWP_SHOWWINDOW);
  // 【关键】窗口尺寸变了必须**立即**重绘。
  // 原来只调 InvalidateRect（只是标记为脏，等消息循环），
  // 结果 WM_PAINT 在 SetWindowPos 之前就以 10x10 跑过一次，
  // 之后再也没有新的 WM_PAINT —— 背景图被画在 10x10 的窗口上，
  // 放大后看到的就是白底（bridge.log 里只有一条 [paint] w=10 h=10 就是这个）。
  InvalidateRect(g_wnd, nullptr, TRUE);
  UpdateWindow(g_wnd);
  RedrawWindow(g_wnd, nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW | RDW_ALLCHILDREN);
}

void Hide() {
  // 【根因修复】隐藏时必须让引擎放弃当前组合，并清掉本地残留状态。
  // 否则：搜索框里敲了 sss 没选词就关掉开始菜单，
  // 引擎那边 composing 仍是 true、bridge 这边 g_comp 也还留着，
  // 下次一点搜索框就会把旧的组合串和旧候选原样再画一遍（用户实测
  // 「点一下就冒出旧候选窗」）。
  {
    NysrfKeyReq cancelReq{};
    g_pipe.Request(NYSRF_REQ_CANCEL, cancelReq, nullptr);
  }
  // 关键：清掉本地状态。原来注释写"调用方可能还要读"所以没清，
  // 结果就是点一下又冒出旧候选窗。Hide 之后不该再留下可显示内容。
  g_comp.clear();
  g_cands.clear();
  g_sel = 0;
  if (g_wnd) ShowWindow(g_wnd, SW_HIDE);
}

// 【注入防护】Inject 通过 SendInput 注入 Unicode 文本，而我们的低层键盘钩子
// 会收到**所有**键盘事件（包括自己注入的）。不做防护就会：
//   上屏「山东省」-> 钩子把它当新输入 -> 再问引擎 -> 组合重新出现 -> 候选窗又冒出来
// 用户实测就是「已经选了词，候选窗还在」。
static bool g_injecting = false;

// 【前台变化监听】按 Esc 关闭开始菜单时，Esc 被搜索框自己吃掉，
// 我们的键盘钩子收不到 —— 于是 Hide() 没被调用，候选窗就一直挂在屏幕上，
// 下次点开搜索框又看到它（用户反馈点一下就冒出旧候选窗）。
// 用 WinEvent 监听前台切换，一旦不再是 CoreWindow 宿主就立刻隐藏。
static HWINEVENTHOOK g_foreHook = nullptr;

static bool IsCoreWindowClass(HWND h) {
  if (!h) return false;
  wchar_t cls[160] = L"";
  if (!GetClassNameW(h, cls, 160)) return false;
  return wcsstr(cls, L"Windows.UI.Core.CoreWindow") != nullptr;
}

static void CALLBACK ForegroundProc(HWINEVENTHOOK, DWORD, HWND hwnd, LONG,
                                    LONG, DWORD, DWORD) {
  HWND fg = GetForegroundWindow();
  if (!IsCoreWindowClass(fg)) {
    // 前台已不是搜索框/开始菜单 -> 清状态并隐藏
    Hide();
  } else {
    (void)hwnd;
  }
}

static void EnsureForegroundHook() {
  if (g_foreHook) return;
  g_foreHook = SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND,
                               nullptr, ForegroundProc, 0, 0,
                               WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
}

void Inject(const std::wstring& s) {
  if (s.empty()) return;
  struct InjectGuard {
    InjectGuard() { g_injecting = true; }
    ~InjectGuard() { g_injecting = false; }
  } guard;
  std::vector<INPUT> ins;
  ins.reserve(s.size() * 2);
  for (wchar_t ch : s) {
    INPUT a{};
    a.type = INPUT_KEYBOARD;
    a.ki.wScan = ch;
    a.ki.dwFlags = KEYEVENTF_UNICODE;
    ins.push_back(a);
    INPUT b = a;
    b.ki.dwFlags = KEYEVENTF_UNICODE | KEYEVENTF_KEYUP;
    ins.push_back(b);
  }
  SendInput((UINT)ins.size(), ins.data(), sizeof(INPUT));
}

// ---------- 与引擎交互 ----------
bool AskKey(UINT vk, BYTE down, NysrfResp* resp) {
  NysrfKeyReq req{};
  req.vkey = vk;
  req.scan = 0;
  req.down = down;
  if (down && (GetKeyState(VK_CAPITAL) & 1)) req.down |= 2; // Caps Lock -> 大写直通
  req.shift = (GetKeyState(VK_SHIFT) & 0x8000) ? 1 : 0;
  req.ctrl = (GetKeyState(VK_CONTROL) & 0x8000) ? 1 : 0;
  req.alt = (GetKeyState(VK_MENU) & 0x8000) ? 1 : 0;
  POINT pt{};
  GetCursorPos(&pt);
  req.caret.left = pt.x;
  req.caret.top = pt.y;
  req.caret.right = pt.x + 1;
  req.caret.bottom = pt.y + 20;
  return g_pipe.Request(NYSRF_REQ_KEY, req, resp);
}

// 本进程是否前台
bool IsOurForeground() {
  HWND fg = GetForegroundWindow();
  if (!fg) return false;
  DWORD pid = 0;
  GetWindowThreadProcessId(fg, &pid);
  return pid == GetCurrentProcessId();
}

// ---------- 键盘钩子 ----------
LRESULT CALLBACK LLProc(int code, WPARAM w, LPARAM l) {
  if (code != HC_ACTION) return CallNextHookEx(g_hook, code, w, l);
  // 【注入防护】Inject() 用 SendInput 上屏，钩子会收到这些注入的键。
  // 不过滤的话：上屏「山东省」-> 钩子当新输入 -> 再问引擎 -> 组合重现
  // -> 候选窗再次冒出（用户实测「已经选了词候选窗还在」）。
  if (g_injecting) return CallNextHookEx(g_hook, code, w, l);
  if (w == WM_KEYDOWN || w == WM_SYSKEYDOWN || w == WM_KEYUP || w == WM_SYSKEYUP) {
    const KBDLLHOOKSTRUCT* kk = (const KBDLLHOOKSTRUCT*)l;
    if (kk && (kk->flags & LLKHF_INJECTED)) return CallNextHookEx(g_hook, code, w, l);
  }
  if (g_tsfActivated.load()) return CallNextHookEx(g_hook, code, w, l);  // TSF 接管
  if (!IsOurForeground()) return CallNextHookEx(g_hook, code, w, l);     // 只管自己
  if (w != WM_KEYDOWN && w != WM_SYSKEYDOWN) return CallNextHookEx(g_hook, code, w, l);

  const KBDLLHOOKSTRUCT* k = (const KBDLLHOOKSTRUCT*)l;
  const UINT vk = k->vkCode;
  const bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
  const bool alt = (GetKeyState(VK_MENU) & 0x8000) != 0;
  const bool win = (GetKeyState(VK_LWIN) & 0x8000) || (GetKeyState(VK_RWIN) & 0x8000);
  if (ctrl || alt || win) {
    if (!g_comp.empty()) {
      std::lock_guard<std::mutex> g(g_mu);
      g_comp.clear();
      g_cands.clear();
      Hide();
    }
    return CallNextHookEx(g_hook, code, w, l);
  }

  bool handled = false;
  {
    std::lock_guard<std::mutex> g(g_mu);
    const bool composing = !g_comp.empty();

    g_lastActivity = GetTickCount();   // 有按键就刷新活动时间
    if (!composing) {
      // 空闲：只接管字母
      const bool letter = (vk >= 'A' && vk <= 'Z');
      if (letter) {
        NysrfResp r{};
        if (!AskKey(vk, 1, &r)) return CallNextHookEx(g_hook, code, w, l);
        if (!r.composing) return CallNextHookEx(g_hook, code, w, l);
        g_comp = r.comp;
        g_cands.clear();
        for (int i = 0; i < (int)r.candCount && i < 9; ++i) g_cands.emplace_back(r.cand[i].text);
        g_sel = r.selCand;
        handled = true;
      }
    } else {
      // 组合中
      if (vk == VK_SPACE || (vk >= '1' && vk <= '9')) {
        NysrfResp r{};
        AskKey(vk, 1, &r);
        if (r.commit[0]) {
          Inject(r.commit);
          // 【分段上屏】引擎可能同时返回 commit 和 composing：
          // 上屏「但是当」之后还剩拼音要继续组合，直接清空会让引擎与
          // bridge 的状态错位，候选窗停在旧内容（用户实测）。
          if (r.composing) {
            g_comp = r.comp;
            g_cands.clear();
            for (int ci = 0; ci < (int)r.candCount && ci < 9; ++ci)
              g_cands.emplace_back(r.cand[ci].text);
            g_sel = r.selCand;
            if (g_comp.empty()) { g_cands.clear(); Hide(); }
            else Repaint();
          } else {
            g_comp.clear();
            g_cands.clear();
            Hide();
          }
          handled = true;
        }
      } else if (vk == VK_BACK) {
        NysrfResp r{};
        AskKey(vk, 1, &r);
        g_comp = r.comp;
        g_cands.clear();
        for (int i = 0; i < (int)r.candCount && i < 9; ++i) g_cands.emplace_back(r.cand[i].text);
        if (g_comp.empty()) {
          g_cands.clear();
          Hide();
        }
        handled = true;
      } else if (vk == VK_ESCAPE) {
        AskKey(vk, 1, nullptr);
        g_comp.clear();
        g_cands.clear();
        Hide();
        handled = true;
      } else if (vk == VK_RETURN) {
        Inject(g_comp);   // 原样上屏
        g_comp.clear();
        g_cands.clear();
        Hide();
        handled = true;
      } else if (vk >= 'A' && vk <= 'Z') {
        NysrfResp r{};
        AskKey(vk, 1, &r);
        g_comp = r.comp;
        g_cands.clear();
        for (int i = 0; i < (int)r.candCount && i < 9; ++i) g_cands.emplace_back(r.cand[i].text);
        g_sel = r.selCand;
        handled = true;
      }
    }

    if (handled) {
      if (!g_comp.empty() && !g_cands.empty()) {
        POINT pt{};
        GetCursorPos(&pt);
        g_caretX = pt.x;
        g_caretY = pt.y + 24;
        Repaint();
      }
    }
  }
  return handled ? 1 : CallNextHookEx(g_hook, code, w, l);
}

// ---------- 轮询后备（AppContainer 里钩子装不上时的方案）----------
// GetAsyncKeyState 在 AppContainer 里可用；只是无法拦截按键，
// 所以每检测到一个字母键按下，先发一个退格把应用收到的字母删掉。
void PollProcess(unsigned vk) {
  if (g_tsfActivated.load()) return;
  if (!IsOurForeground()) return;
  const bool composing = !g_comp.empty();
  if (!composing) {
    if (vk < 'A' || vk > 'Z') return;
    // 先把应用收到的那个字母删掉
    INPUT del[2] = {};
    del[0].type = INPUT_KEYBOARD;
    del[0].ki.wVk = VK_BACK;
    del[1] = del[0];
    del[1].ki.dwFlags = KEYEVENTF_KEYUP;
    SendInput(2, del, sizeof(INPUT));
    NysrfResp r{};
    if (!AskKey(vk, 1, &r)) return;
    if (!r.composing) return;
    std::lock_guard<std::mutex> g(g_mu);
    g_comp = r.comp;
    g_cands.clear();
    for (int i = 0; i < (int)r.candCount && i < 9; ++i) g_cands.emplace_back(r.cand[i].text);
    g_sel = r.selCand;
    g_caretX = 100;
    g_caretY = 200;
    Repaint();
    return;
  }
  // 组合中
  NysrfResp r{};
  std::lock_guard<std::mutex> g(g_mu);
  if (vk == VK_SPACE || (vk >= '1' && vk <= '9')) {
    AskKey(vk, 1, &r);
    if (r.commit[0]) {
      Inject(r.commit);
      // 与上面同理：commit 后若仍在组合，用 r.comp 续上，别清空
      if (r.composing) {
        g_comp = r.comp;
        g_cands.clear();
        for (int ci = 0; ci < (int)r.candCount && ci < 9; ++ci)
          g_cands.emplace_back(r.cand[ci].text);
        g_sel = r.selCand;
        if (g_comp.empty()) { g_cands.clear(); Hide(); }
        else Repaint();
      } else {
        g_comp.clear(); g_cands.clear(); Hide();
      }
    } else { return; }
  } else if (vk == VK_BACK) {
    AskKey(vk, 1, &r);
    g_comp = r.comp;
    g_cands.clear();
    for (int i = 0; i < (int)r.candCount && i < 9; ++i) g_cands.emplace_back(r.cand[i].text);
    if (g_comp.empty()) { g_cands.clear(); Hide(); }
  } else if (vk == VK_ESCAPE) {
    AskKey(vk, 1, nullptr);
    g_comp.clear(); g_cands.clear(); Hide();
  } else if (vk >= 'A' && vk <= 'Z') {
    NysrfResp r2{};
    AskKey(vk, 1, &r2);
    g_comp = r2.comp;
    g_cands.clear();
    for (int i = 0; i < (int)r2.candCount && i < 9; ++i) g_cands.emplace_back(r2.cand[i].text);
    g_sel = r2.selCand;
  } else { return; }
  // 应用收到的是原始字母，抹掉它
  INPUT del[2] = {};
  del[0].type = INPUT_KEYBOARD;
  del[0].ki.wVk = VK_BACK;
  del[1] = del[0];
  del[1].ki.dwFlags = KEYEVENTF_KEYUP;
  SendInput(2, del, sizeof(INPUT));
  if (!g_comp.empty() && !g_cands.empty()) Repaint();
}

DWORD WINAPI PollProc(LPVOID) {
  struct K { unsigned vk; bool was; };
  K keys[40];
  int n = 0;
  for (unsigned v = 'A'; v <= 'Z'; ++v) keys[n++] = {v, false};
  keys[n++] = {VK_SPACE, false};
  keys[n++] = {VK_BACK, false};
  keys[n++] = {VK_RETURN, false};
  keys[n++] = {VK_ESCAPE, false};
  for (unsigned v = '1'; v <= '9'; ++v) keys[n++] = {v, false};
  while (!g_stopWatchdog.load()) {
    Sleep(20);
    for (int i = 0; i < n; ++i) {
      const bool now = (GetAsyncKeyState(keys[i].vk) & 0x8000) != 0;
      if (now && !keys[i].was) PollProcess(keys[i].vk);
      keys[i].was = now;
    }
  }
  return 0;
}

DWORD WINAPI ThreadProc(LPVOID) {
  g_tid = GetCurrentThreadId();
  // 【不在这里建窗】占位窗口的 owner 是 nullptr，z-band 天生就低，
  // 一旦建出来就会一直被开始菜单面板挡住（用户实测"候选窗在下面被挡住"）。
  // 窗口改为在**首次真正要显示时**用当时的搜索框窗口当 owner 创建，
  // 这样一次就建在正确的 z-band 上，也不需要为了换 owner 去重建。
  (void)0;
  SetLastError(0);
  g_hook = SetWindowsHookExW(WH_KEYBOARD_LL, LLProc, g_hInst, 0);
  if (!g_hook) {
    wchar_t m[128];
    wsprintfW(m, L"[bridge] hook install FAILED err=%lu -> polling", GetLastError());
    NysrfDbgLog(m);
    HANDLE ph = CreateThread(nullptr, 0, PollProc, nullptr, 0, nullptr);
    if (ph) CloseHandle(ph);
  } else {
    NysrfDbgLog(L"[bridge] keyboard hook installed");
  }
  MSG msg;
  while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
    TranslateMessage(&msg);
    DispatchMessageW(&msg);
  }
  if (g_hook) UnhookWindowsHookEx(g_hook);
  return 0;
}

} // namespace

// 由 dllmain 在 DLL_PROCESS_ATTACH 时调用（一次）
void NysrfBridgeStart(HINSTANCE hInst) {
  if (g_started.exchange(true)) return;
  g_hInst = hInst;
  HANDLE th = CreateThread(nullptr, 0, ThreadProc, nullptr, 0, nullptr);
  if (th) CloseHandle(th);
}


// 【关键】在宿主进程内直接显示候选窗（与 CoreWindow 同 z-band，能盖过开始菜单）
void NysrfBridgeShowCand(const std::wstring* cands, int n, int sel,
                         const std::wstring& comp, int x, int y,
                         int page, int pages) {
  std::lock_guard<std::mutex> g(g_mu);
  g_comp = comp;
  g_cands.clear();
  for (int i = 0; i < n && i < 9; ++i) g_cands.push_back(cands[i]);
  g_sel = sel;
  g_page = page;
  g_pages = pages < 1 ? 1 : pages;
  g_caretX = x;
  g_caretY = y;
  g_lastActivity = GetTickCount();   // 刷新活动时间（超时清理用）
  EnsureForegroundHook();            // 确保前台变化监听已装
  BridgeLog(L"[show] comp=%s cands=%d", g_comp.c_str(), (int)g_cands.size());
  if (g_comp.empty()) {
    Hide();
    return;
  }
  Repaint();
}

void NysrfBridgeHideCand() {
  std::lock_guard<std::mutex> g(g_mu);
  g_comp.clear();
  g_cands.clear();
  Hide();
}
