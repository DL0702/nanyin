// 截图功能（热键 → 冻结全屏快照 → 拖拽框选 → 剪贴板 + 可选存 PNG）。
// 独立线程跑遮罩窗口，消息自循环，不碰主线程；像素全部手工处理：
// ULW 要求预乘 alpha，而 GDI 不写 alpha 字节 —— 每一步都显式管好 alpha
// （快照后统一 A=255；遮罩区缩 RGB 并 A=255；徽标底 A=160；白字按亮度当 alpha）。
#include <windows.h>
#include <windowsx.h>
#include <shlobj.h>
#include <wincodec.h>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <string>
#include "server/capture.h"
#include "server/candwindow.h" // UiCurrentTheme：边框色跟随当前主题强调色

#pragma comment(lib, "shell32.lib")

namespace {

const int kHotkeyId = 0xA055; // RegisterHotKey 的原子 ID（同一 HWND 下不得与他用冲突）
const int kHotkeyCount = 3;
const UINT kCancelTimer = 2; // 区分"单击取消"与"双击全屏"的延迟时钟

struct HotkeyDef {
  UINT mods;
  UINT vk;
  const wchar_t* label;
};
const HotkeyDef kHotkeys[kHotkeyCount] = {
    {MOD_CONTROL | MOD_ALT, 'X', L"Ctrl+Alt+X"},
    {MOD_CONTROL | MOD_SHIFT, 'X', L"Ctrl+Shift+X"},
    {MOD_CONTROL | MOD_ALT, 'A', L"Ctrl+Alt+A"},
};

DWORD RegGetDword(const wchar_t* name, DWORD def) {
  DWORD v = def, cb = sizeof(v);
  if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\nysrf", name, RRF_RT_REG_DWORD, nullptr, &v,
                   &cb) == ERROR_SUCCESS)
    return v;
  return def;
}

// 诊断日志（%TEMP%\nysrf-capture.log）
void CLog(const wchar_t* what) {
  wchar_t path[MAX_PATH];
  UINT n = GetTempPathW(MAX_PATH, path);
  if (n == 0 || n >= MAX_PATH - 32) return;
  lstrcatW(path, L"nysrf-capture.log");
  HANDLE f = CreateFileW(path, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                         OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (f == INVALID_HANDLE_VALUE) return;
  SYSTEMTIME st;
  GetLocalTime(&st);
  wchar_t line[512];
  int len = swprintf_s(line, L"[%02d:%02d:%02d] %s\r\n", st.wHour, st.wMinute, st.wSecond, what);
  DWORD done = 0;
  WriteFile(f, line, (DWORD)len * 2, &done, nullptr);
  CloseHandle(f);
}

// ---- 快照：整块虚拟屏一次性抓进顶向下 32bpp DIB（后续框选都从这份冻结像素裁） ----
struct Snap {
  int x = 0, y = 0, w = 0, h = 0; // 虚拟屏原点与尺寸（物理像素，进程已 SetProcessDPIAware）
  HDC dc = nullptr;
  HBITMAP dib = nullptr;
  BYTE* bits = nullptr;
};

bool SnapGrab(Snap& s) {
  s.x = GetSystemMetrics(SM_XVIRTUALSCREEN);
  s.y = GetSystemMetrics(SM_YVIRTUALSCREEN);
  s.w = GetSystemMetrics(SM_CXVIRTUALSCREEN);
  s.h = GetSystemMetrics(SM_CYVIRTUALSCREEN);
  if (s.w <= 0 || s.h <= 0 || s.w > 16384 || s.h > 16384) return false;
  HDC scr = GetDC(nullptr);
  s.dc = CreateCompatibleDC(scr);
  BITMAPINFO bi{};
  bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
  bi.bmiHeader.biWidth = s.w;
  bi.bmiHeader.biHeight = -s.h; // 顶向下
  bi.bmiHeader.biPlanes = 1;
  bi.bmiHeader.biBitCount = 32;
  bi.bmiHeader.biCompression = BI_RGB;
  s.dib = CreateDIBSection(scr, &bi, DIB_RGB_COLORS, (void**)&s.bits, nullptr, 0);
  if (s.dc && s.dib && s.bits) {
    HBITMAP old = (HBITMAP)SelectObject(s.dc, s.dib);
    // 必须显式从屏幕 DC 取内容：NULL 源 DC 的 BitBlt 在部分机器上整张黑屏（实测）
    BitBlt(s.dc, 0, 0, s.w, s.h, scr, s.x, s.y, SRCCOPY | CAPTUREBLT);
    SelectObject(s.dc, old);
  }
  ReleaseDC(nullptr, scr);
  if (!s.dc || !s.dib || !s.bits) return false;
  // GDI 不写 alpha 字节：整张快照统一置成不透明，ULW 的预乘要求由后面每一步自己维持
  const size_t total = (size_t)s.w * s.h * 4;
  for (size_t i = 3; i < total; i += 4) s.bits[i] = 255;
  return true;
}

void SnapFree(Snap& s) {
  if (s.dib) DeleteObject(s.dib);
  if (s.dc) DeleteDC(s.dc);
  s = {};
}

// ---- 截屏会话状态（同一时刻最多一次，g_active 守卫） ----
struct CapState {
  Snap snap;      // 冻结原图（永远不动，裁剪来源）
  Snap pres;      // 每帧呈现的合成结果
  HWND wnd = nullptr;
  bool dragging = false;
  POINT s0{}, s1{}; // 拖拽起止点（窗口客户区 == 快照坐标）
  HWND prevFg = nullptr;
  bool pendingCancel = false;
};
CapState g_cap;
volatile LONG g_active = 0;

RECT SelRect() { // 归一化后的框选矩形
  RECT r{g_cap.s0.x, g_cap.s0.y, g_cap.s1.x, g_cap.s1.y};
  if (r.left > r.right) { int t = r.left; r.left = r.right; r.right = t; }
  if (r.top > r.bottom) { int t = r.top; r.top = r.bottom; r.bottom = t; }
  return r;
}

void Present();

// 遮罩呈现：原图拷进呈现缓冲 → 框外压暗 → 边框 → 尺寸徽标 → 顶部提示 → ULW 上屏
void Present() {
  Snap& s = g_cap.snap;
  Snap& p = g_cap.pres;
  memcpy(p.bits, s.bits, (size_t)s.w * s.h * 4);
  RECT sel = g_cap.dragging || g_cap.s1.x != g_cap.s0.x || g_cap.s1.y != g_cap.s0.y
                 ? SelRect()
                 : RECT{0, 0, 0, 0};
  const int dimNum = 158, dimDen = 256; // 压暗到 62%
  auto dimRect = [&](RECT r) {
    r.left = r.left < 0 ? 0 : r.left;
    r.top = r.top < 0 ? 0 : r.top;
    r.right = r.right > s.w ? s.w : r.right;
    r.bottom = r.bottom > s.h ? s.h : r.bottom;
    for (int yy = r.top; yy < r.bottom; ++yy) {
      BYTE* row = p.bits + (size_t)yy * s.w * 4 + (size_t)r.left * 4;
      for (int xx = r.left; xx < r.right; ++xx, row += 4) {
        row[0] = (BYTE)(row[0] * dimNum / dimDen);
        row[1] = (BYTE)(row[1] * dimNum / dimDen);
        row[2] = (BYTE)(row[2] * dimNum / dimDen);
        row[3] = 255;
      }
    }
  };
  if (sel.right > sel.left && sel.bottom > sel.top) {
    dimRect(RECT{0, 0, s.w, sel.top});
    dimRect(RECT{0, sel.top, sel.left, sel.bottom});
    dimRect(RECT{0, sel.bottom, s.w, s.h});
    // sel 区不压暗（快照 alpha 已全为 255，直接在原像素上画边框/徽标）
    // 强调色边框（跟随主题 firstColor）
    COLORREF ac = UiCurrentTheme().firstColor;
    auto borderPx = [&](int x, int y) {
      if (x < 0 || y < 0 || x >= s.w || y >= s.h) return;
      BYTE* px = p.bits + ((size_t)y * s.w + x) * 4;
      px[0] = GetBValue(ac);
      px[1] = GetGValue(ac);
      px[2] = GetRValue(ac);
      px[3] = 255;
    };
    for (int x = sel.left; x < sel.right; ++x) {
      borderPx(x, sel.top);
      if (sel.top + 1 < sel.bottom) borderPx(x, sel.bottom - 1);
    }
    for (int y = sel.top; y < sel.bottom; ++y) {
      borderPx(sel.left, y);
      if (sel.left + 1 < sel.right) borderPx(sel.right - 1, y);
    }
    // 尺寸徽标：半透明黑底 + 白字。白字按"亮度即 alpha"补预乘（白字压黑底的正确预乘）。
    wchar_t sz[32];
    swprintf_s(sz, L"%d × %d", sel.right - sel.left, sel.bottom - sel.top);
    HDC dc = p.dc;
    HBITMAP old = (HBITMAP)SelectObject(dc, p.dib);
    int bw = 96, bh = 26;
    int bx = sel.left, by = sel.top - bh - 4; // 贴框上沿；贴不到屏幕就放进框内
    if (by < 2) by = sel.top + 6;
    if (bx < 2) bx = 2;
    if (bx + bw > s.w) bx = s.w - bw - 2;
    RECT brc{bx, by, bx + bw, by + bh};
    for (int yy = brc.top; yy < brc.bottom; ++yy) {
      BYTE* row = p.bits + (size_t)yy * s.w * 4 + (size_t)brc.left * 4;
      for (int xx = brc.left; xx < brc.right; ++xx, row += 4) {
        row[0] = row[1] = row[2] = 0;
        row[3] = 165;
      }
    }
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, RGB(255, 255, 255));
    // 必须灰阶抗锯齿：ClearType 的彩色子像素边会破坏"亮度即 alpha"的预乘补正
    HFONT f = CreateFontW(-15, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                          CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY, DEFAULT_PITCH,
                          L"Microsoft YaHei");
    HFONT of = (HFONT)SelectObject(dc, f);
    RECT trc{brc.left + 8, brc.top, brc.right - 8, brc.bottom};
    DrawTextW(dc, sz, -1, &trc, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    SelectObject(dc, of);
    DeleteObject(f);
    for (int yy = brc.top; yy < brc.bottom; ++yy) {
      BYTE* row = p.bits + (size_t)yy * s.w * 4 + (size_t)brc.left * 4;
      for (int xx = brc.left; xx < brc.right; ++xx, row += 4) {
        BYTE lum = row[0] > row[1] ? (row[0] > row[2] ? row[0] : row[2])
                                   : (row[1] > row[2] ? row[1] : row[2]);
        row[3] = lum > 165 ? lum : 165; // 有字的像素按亮度，纯底像素保持半透明
      }
    }
  }
  // 顶部提示条（整次截屏期间常驻）
  {
    HDC dc = p.dc;
    HBITMAP old = (HBITMAP)SelectObject(dc, p.dib);
    const wchar_t* hint = L"拖拽框选区域 · 双击全屏 · Esc 取消";
    HFONT f = CreateFontW(-15, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                          CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY, DEFAULT_PITCH,
                          L"Microsoft YaHei");
    HFONT of = (HFONT)SelectObject(dc, f);
    SIZE ts{};
    GetTextExtentPoint32W(dc, hint, (int)wcslen(hint), &ts);
    int bw = ts.cx + 32, bh = ts.cy + 14;
    int bx = (s.w - bw) / 2, by = 18;
    RECT brc{bx, by, bx + bw, by + bh};
    for (int yy = brc.top; yy < brc.bottom; ++yy) {
      BYTE* row = p.bits + (size_t)yy * s.w * 4 + (size_t)brc.left * 4;
      for (int xx = brc.left; xx < brc.right; ++xx, row += 4) {
        row[0] = row[1] = row[2] = 0;
        row[3] = 165;
      }
    }
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, RGB(255, 255, 255));
    RECT trc{brc.left + 16, brc.top, brc.right - 16, brc.bottom};
    DrawTextW(dc, hint, -1, &trc, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    SelectObject(dc, of);
    DeleteObject(f);
    for (int yy = brc.top; yy < brc.bottom; ++yy) {
      BYTE* row = p.bits + (size_t)yy * s.w * 4 + (size_t)brc.left * 4;
      for (int xx = brc.left; xx < brc.right; ++xx, row += 4) {
        BYTE lum = row[0] > row[1] ? (row[0] > row[2] ? row[0] : row[2])
                                   : (row[1] > row[2] ? row[1] : row[2]);
        row[3] = lum > 165 ? lum : 165;
      }
    }
  }
  // ULW 上屏（窗口 == 快照尺寸，一次贴满）
  HDC scr = GetDC(nullptr);
  POINT src{0, 0};
  SIZE wsz{s.w, s.h};
  BLENDFUNCTION bf{AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
  UpdateLayeredWindow(g_cap.wnd, scr, nullptr, &wsz, p.dc, &src, 0, &bf, ULW_ALPHA);
  ReleaseDC(nullptr, scr);
}

// 裁剪 → CF_DIB 剪贴板
bool CropToClipboard(const RECT& sel) {
  Snap& s = g_cap.snap;
  int w = sel.right - sel.left, h = sel.bottom - sel.top;
  if (w <= 0 || h <= 0) return false;
  SIZE_T hdr = sizeof(BITMAPINFOHEADER);
  SIZE_T stride = (SIZE_T)w * 4;
  SIZE_T total = hdr + stride * h;
  HGLOBAL g = GlobalAlloc(GMEM_MOVEABLE, total);
  if (!g) return false;
  BYTE* dst = (BYTE*)GlobalLock(g);
  if (!dst) {
    GlobalFree(g);
    return false;
  }
  BITMAPINFOHEADER bi{};
  bi.biSize = sizeof(bi);
  bi.biWidth = w;
  bi.biHeight = h; // 正高 = 底向上，兼容性最好
  bi.biPlanes = 1;
  bi.biBitCount = 32;
  bi.biCompression = BI_RGB;
  bi.biSizeImage = (DWORD)(stride * h);
  memcpy(dst, &bi, hdr);
  const BYTE* src = s.bits;
  size_t sstride = (size_t)s.w * 4;
  for (int row = 0; row < h; ++row) { // 目标底向上第 row 行 ← 源顶向下第 y+h-1-row 行
    memcpy(dst + hdr + row * stride, src + (SIZE_T)(sel.top + h - 1 - row) * sstride +
                                        (SIZE_T)sel.left * 4,
           stride);
  }
  GlobalUnlock(g);
  if (!OpenClipboard(g_cap.wnd)) {
    GlobalFree(g);
    return false;
  }
  EmptyClipboard();
  // 成功后系统接管这块内存；失败才需要自己释放
  if (!SetClipboardData(CF_DIB, g)) GlobalFree(g);
  CloseClipboard();
  return true;
}

// 裁剪 → PNG 存「图片\nysrf截图\截图_yyyyMMdd_HHMMSS.png」，成功返回路径
bool CropToPng(const RECT& sel, wchar_t* pathOut, DWORD cchOut) {
  Snap& s = g_cap.snap;
  int w = sel.right - sel.left, h = sel.bottom - sel.top;
  if (w <= 0 || h <= 0) return false;
  PWSTR pics = nullptr;
  if (FAILED(SHGetKnownFolderPath(FOLDERID_Pictures, 0, nullptr, &pics))) return false;
  std::wstring dir = std::wstring(pics) + L"\\nysrf截图";
  CoTaskMemFree(pics);
  int shr = SHCreateDirectoryExW(nullptr, dir.c_str(), nullptr);
  if (shr != ERROR_SUCCESS && shr != ERROR_ALREADY_EXISTS && shr != ERROR_FILE_EXISTS) return false;
  SYSTEMTIME st;
  GetLocalTime(&st);
  swprintf_s(pathOut, cchOut, L"%s\\截图_%04d%02d%02d_%02d%02d%02d.png", dir.c_str(), st.wYear,
             st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);

  IWICImagingFactory* fac = nullptr;
  IWICBitmapEncoder* enc = nullptr;
  IWICBitmapFrameEncode* frm = nullptr;
  IPropertyBag2* props = nullptr;
  IWICStream* stream = nullptr;
  bool ok = false;
  do {
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                __uuidof(IWICImagingFactory), (void**)&fac)))
      break;
    if (FAILED(fac->CreateEncoder(GUID_ContainerFormatPng, nullptr, &enc)) || !enc) break;
    if (FAILED(fac->CreateStream(&stream)) || !stream) break;
    if (FAILED(stream->InitializeFromFilename(pathOut, GENERIC_WRITE))) break;
    if (FAILED(enc->Initialize(stream, WICBitmapEncoderNoCache))) break;
    if (FAILED(enc->CreateNewFrame(&frm, &props)) || !frm) break;
    if (FAILED(frm->Initialize(props))) break; // PNG 无需编码选项
    if (FAILED(frm->SetSize((UINT)w, (UINT)h))) break;
    WICPixelFormatGUID pf = GUID_WICPixelFormat32bppBGRA; // 与快照逐字节一致
    if (FAILED(frm->SetPixelFormat(&pf))) break;
    BYTE* row0 = s.bits + (SIZE_T)sel.top * s.w * 4 + (SIZE_T)sel.left * 4;
    if (FAILED(frm->WritePixels((UINT)h, (UINT)(s.w * 4), (UINT)((SIZE_T)s.w * 4 * h), row0)))
      break;
    if (FAILED(frm->Commit())) break;
    if (FAILED(enc->Commit())) break;
    ok = true;
  } while (false);
  if (props) props->Release();
  if (frm) frm->Release();
  if (enc) enc->Release();
  if (stream) stream->Release();
  if (fac) fac->Release();
  return ok;
}

void FinishCrop() {
  RECT sel = SelRect();
  wchar_t msg[128];
  bool clip = CropToClipboard(sel);
  bool saved = false;
  wchar_t path[MAX_PATH * 2]{};
  if (RegGetDword(L"ShotSave", 1) != 0) saved = CropToPng(sel, path, MAX_PATH * 2);
  swprintf_s(msg, L"captured %ldx%ld clip=%d saved=%d", sel.right - sel.left,
             sel.bottom - sel.top, (int)clip, (int)saved);
  CLog(msg);
  DestroyWindow(g_cap.wnd);
}

LRESULT CALLBACK CapWndProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
  switch (msg) {
    case WM_ERASEBKGND:
      return 1;
    case WM_MOUSEMOVE: {
      if (!g_cap.dragging) return 0;
      g_cap.s1.x = GET_X_LPARAM(lp);
      g_cap.s1.y = GET_Y_LPARAM(lp);
      if (g_cap.s1.x < 0) g_cap.s1.x = 0;
      if (g_cap.s1.y < 0) g_cap.s1.y = 0;
      if (g_cap.s1.x >= g_cap.snap.w) g_cap.s1.x = g_cap.snap.w - 1;
      if (g_cap.s1.y >= g_cap.snap.h) g_cap.s1.y = g_cap.snap.h - 1;
      Present();
      return 0;
    }
    case WM_LBUTTONDOWN:
      g_cap.dragging = true;
      g_cap.pendingCancel = false;
      g_cap.s0.x = g_cap.s1.x = GET_X_LPARAM(lp);
      g_cap.s0.y = g_cap.s1.y = GET_Y_LPARAM(lp);
      SetCapture(h);
      return 0;
    case WM_LBUTTONUP: {
      if (g_cap.dragging) {
        g_cap.dragging = false;
        ReleaseCapture();
        g_cap.s1.x = GET_X_LPARAM(lp);
        g_cap.s1.y = GET_Y_LPARAM(lp);
        RECT sel = SelRect();
        if (sel.right - sel.left >= 3 && sel.bottom - sel.top >= 3) {
          KillTimer(h, kCancelTimer);
          FinishCrop(); // 命中框选：裁剪并收工
        } else {
          // 单击没有拖拽：可能是双击全屏的第一下 —— 等一个双击间隔，
          // 等不到就当"点击取消"（避免误截 1px，也保住双击手势）
          g_cap.pendingCancel = true;
          SetTimer(h, kCancelTimer, GetDoubleClickTime(), nullptr);
        }
      }
      return 0;
    }
    case WM_LBUTTONDBLCLK: {
      // 双击 = 全屏截取（右/下开边界取到 w/h 本身，别丢最后一行一列）
      KillTimer(h, kCancelTimer);
      g_cap.pendingCancel = false;
      g_cap.dragging = false;
      g_cap.s0.x = g_cap.s0.y = 0;
      g_cap.s1.x = g_cap.snap.w;
      g_cap.s1.y = g_cap.snap.h;
      FinishCrop();
      return 0;
    }
    case WM_RBUTTONUP:
      DestroyWindow(h);
      return 0;
    case WM_TIMER:
      if (wp == kCancelTimer && g_cap.pendingCancel) DestroyWindow(h); // 单击取消
      return 0;
    case WM_KEYDOWN:
      if (wp == VK_ESCAPE) DestroyWindow(h);
      return 0;
    case WM_DESTROY:
      if (g_cap.prevFg) SetForegroundWindow(g_cap.prevFg); // 焦点还给截屏前的窗口
      PostQuitMessage(0);
      return 0;
  }
  return DefWindowProcW(h, msg, wp, lp);
}

DWORD WINAPI CaptureThreadProc(LPVOID) {
  CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED); // WIC 存 PNG 需要 COM
  Snap& s = g_cap.snap;
  if (!SnapGrab(s)) {
    CLog(L"snapshot failed");
    g_active = 0;
    return 0;
  }
  g_cap.pres = s; // 第二份同规格 DIB 做呈现缓冲
  HDC scr = GetDC(nullptr);
  g_cap.pres.dc = CreateCompatibleDC(scr);
  BITMAPINFO bi{};
  bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
  bi.bmiHeader.biWidth = s.w;
  bi.bmiHeader.biHeight = -s.h;
  bi.bmiHeader.biPlanes = 1;
  bi.bmiHeader.biBitCount = 32;
  bi.bmiHeader.biCompression = BI_RGB;
  g_cap.pres.dib = CreateDIBSection(scr, &bi, DIB_RGB_COLORS, (void**)&g_cap.pres.bits, nullptr, 0);
  ReleaseDC(nullptr, scr);
  if (!g_cap.pres.dc || !g_cap.pres.dib) {
    CLog(L"present buffer failed");
    SnapFree(s);
    g_active = 0;
    return 0;
  }

  static bool clsDone = false;
  if (!clsDone) {
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_DBLCLKS; // 双击全屏需要
    wc.lpfnWndProc = CapWndProc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.hCursor = LoadCursorW(nullptr, IDC_CROSS);
    wc.lpszClassName = L"nysrf_capture";
    RegisterClassExW(&wc);
    clsDone = true;
  }
  g_cap.prevFg = GetForegroundWindow();
  g_cap.wnd = CreateWindowExW(WS_EX_LAYERED | WS_EX_TOPMOST | WS_EX_TOOLWINDOW, L"nysrf_capture",
                              L"", WS_POPUP, s.x, s.y, s.w, s.h, nullptr, nullptr,
                              GetModuleHandleW(nullptr), nullptr);
  if (!g_cap.wnd) {
    CLog(L"overlay window failed");
    SnapFree(s);
    SnapFree(g_cap.pres);
    g_active = 0;
    return 0;
  }
  Present(); // 先合成好再显示，避免闪一帧黑屏
  ShowWindow(g_cap.wnd, SW_SHOW);
  SetForegroundWindow(g_cap.wnd);
  SetFocus(g_cap.wnd);
  CLog(L"overlay shown");

  MSG msg;
  while (GetMessageW(&msg, nullptr, 0, 0)) {
    TranslateMessage(&msg);
    DispatchMessageW(&msg);
  }
  SnapFree(g_cap.pres);
  SnapFree(g_cap.snap);
  g_cap = {};
  CoUninitialize();
  g_active = 0;
  return 0;
}

void ApplyHotkey(HWND mainWnd) {
  UnregisterHotKey(mainWnd, kHotkeyId); // 清掉旧注册；本来没有也无所谓
  if (RegGetDword(L"Screenshot", 1) == 0) {
    CLog(L"hotkey off (Screenshot=0)");
    return;
  }
  DWORD idx = RegGetDword(L"ShotHotkey", 0);
  if (idx >= kHotkeyCount) idx = 0;
  if (RegisterHotKey(mainWnd, kHotkeyId, kHotkeys[idx].mods, kHotkeys[idx].vk)) {
    CLog(kHotkeys[idx].label);
  } else {
    wchar_t m[96];
    swprintf_s(m, L"RegisterHotKey %s FAILED err=%lu", kHotkeys[idx].label, GetLastError());
    CLog(m);
  }
}

HWND g_mainWnd = nullptr;

} // namespace

void CaptureStartup(HWND mainWnd) {
  g_mainWnd = mainWnd;
  ApplyHotkey(mainWnd);
}

void CaptureReload() {
  if (g_mainWnd) ApplyHotkey(g_mainWnd);
}

bool CaptureOnHotkey(WPARAM id) {
  if ((int)id != kHotkeyId) return false;
  // 不只看热键是否注册过：开关关闭（或别的进程直接投递 WM_HOTKEY）时一律忽略，
  // 否则设置页关了开关、消息仍能拉起遮罩
  if (RegGetDword(L"Screenshot", 1) == 0) return true; // 是我们的热键，但功能已关：吃掉
  if (InterlockedCompareExchange(&g_active, 1, 0) != 0) return true; // 已在截屏：吃掉这次热键
  HANDLE t = CreateThread(nullptr, 0, CaptureThreadProc, nullptr, 0, nullptr);
  if (t) CloseHandle(t);
  return true;
}

const wchar_t* CaptureHotkeyLabel(int idx) {
  if (idx < 0 || idx >= kHotkeyCount) idx = 0;
  return kHotkeys[idx].label;
}

int CaptureHotkeyCount() {
  return kHotkeyCount;
}
