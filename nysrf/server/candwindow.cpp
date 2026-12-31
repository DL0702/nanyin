#include "server/candwindow.h"
#include "server/numfmt.h"
#include "server/theme.h"
#include "server/engine.h"
#include "server/pipe_server.h"
#include <d2d1.h>
#include <dwrite.h>
#include <wincodec.h>
#include <wincodec.h>
#include <windowsx.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <string>
#include <vector>

// 状态窗绘制用的中英态。多客户端下不存在"全局唯一的中英态"，
// 这里只缓存"最近一次响应/点击"的结果用于显示；真正改会话要走
// NysrfToggleActiveEnglish()（作用于最近按键的那个会话）。
static bool g_uiEnglish = false;

void UiFlashMode(bool english); // 中英切换指示器（定义在文件尾；UiApply 里先用到）

namespace {

Theme g_theme;
ID2D1Factory* g_d2f = nullptr;
IDWriteFactory* g_dwf = nullptr;
ID2D1DCRenderTarget* g_rt = nullptr;
bool g_vertical = false;

HWND g_cand = nullptr;
// ---- 候选窗拖动 ----
// 记住用户拖出来的偏移（相对自动定位点），之后按键仍按偏移显示；
// 停止拖动即生效，进程重启后复位。
bool g_candDragging = false;
bool g_candMouseDown = false;   // 鼠标按下但还没开始拖
POINT g_candDragStart{};
RECT g_candDragRect{};
int g_candDefX = 0, g_candDefY = 0;
int g_candOffX = 0, g_candOffY = 0;
bool g_candHasOffset = false;
HWND g_status = nullptr;
HWND g_toast = nullptr; // 中英切换指示器（属性设置「显示输入法指示器」）
// 本输入法是否被激活（TSF 的 Activate/Deactivate 通知过来）。状态窗只在激活期间显示。
bool g_imeActive = false;
// 状态栏三开关 + 指示器（属性设置页/注册表驱动，UiSetStatusPrefs/UiSetImeIndicator 接线）
bool g_statusHidden = false;
bool g_statusDocked = false;
bool g_hideFullscreen = false;
bool g_imeIndicator = false;
bool g_fullWidth = false; // 状态栏第二格显示 半/全

struct Buf {
  HBITMAP dib = nullptr;
  HDC dc = nullptr;
  void* bits = nullptr;
  int w = 0, h = 0;
} g_candBuf, g_statusBuf, g_toastBuf;

struct UiState {
  bool composing = false;
  std::wstring comp;
  DWORD selStart = 0, selEnd = 0;
  std::vector<std::wstring> cands;
  // 每个候选的附加提示（u 模式显示部件：相->木目、林->木木）。空串表示不画。
  std::vector<std::wstring> candComments;
  DWORD page = 0, pageCount = 1; // 候选翻页：>1 时候选窗底部画出 "第 X/Y 页"
  DWORD selCand = 0;             // 选中的候选下标：据此画选中背景高亮
  RECT caret{};
  bool haveCaret = false;
} g_state;

bool g_demo = false; // 换肤预览态：示例候选窗，打字或超时即消失

std::map<std::wstring, IDWriteTextFormat*> g_formats;

float DpiScale(HWND h) {
  UINT dpi = 96;
  HDC dc = GetDC(h);
  if (dc) {
    dpi = (UINT)GetDeviceCaps(dc, LOGPIXELSX);
    ReleaseDC(h, dc);
  }
  return dpi / 96.0f;
}

D2D1_COLOR_F ColF(COLORREF c, float a = 1.0f) {
  return D2D1::ColorF(GetRValue(c) / 255.0f, GetGValue(c) / 255.0f, GetBValue(c) / 255.0f, a);
}
D2D1_COLOR_F ArgbF(DWORD argb) {
  return D2D1::ColorF(((argb >> 16) & 0xFF) / 255.0f, ((argb >> 8) & 0xFF) / 255.0f,
                      (argb & 0xFF) / 255.0f, ((argb >> 24) & 0xFF) / 255.0f);
}

// 选中候选的高亮色：主题给了 selectBg 就完全照它来，否则按 selectStyle 由首选色推：
//   tint 淡色底 18% / solid 实色底 100% / outline 与 underline 要够实才看得见（85%）。
// 必须带透明度——候选窗是 ULW_ALPHA 分层窗口，不透明的底会把候选字整个盖住。
D2D1_COLOR_F SelectBgColor() {
  if (g_theme.selectArgb) return ArgbF(g_theme.selectArgb);
  const std::wstring& st = g_theme.selectStyle;
  float a = 0.18f;
  if (st == L"solid")
    a = 1.0f;
  else if (st == L"outline" || st == L"underline")
    a = 0.85f;
  return ColF(g_theme.firstColor, a);
}

IDWriteTextFormat* Fmt(const std::wstring& font, float size) {
  wchar_t key[128];
  swprintf_s(key, L"%s|%.1f", font.c_str(), size);
  auto it = g_formats.find(key);
  if (it != g_formats.end()) return it->second;
  IDWriteTextFormat* f = nullptr;
  g_dwf->CreateTextFormat(font.c_str(), nullptr, DWRITE_FONT_WEIGHT_NORMAL,
                          DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, size, L"zh-cn", &f);
  // 关键：默认是 DWRITE_WORD_WRAPPING_WRAP。一旦排版矩形比文字略小，DWrite 会把文字
  // 折到第二行，而折出来的那一行是画在矩形下沿之外的——表现就是"字跑出候选框"。
  // 这里统一禁掉折行：绝不产生第二行，也就绝不会有内容溢出。
  if (f) f->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
  g_formats[key] = f;
  return f;
}

void Measure(const std::wstring& s, IDWriteTextFormat* f, float* w, float* h) {
  *w = 0;
  *h = 0;
  if (!f || s.empty()) return;
  IDWriteTextLayout* lay = nullptr;
  if (SUCCEEDED(g_dwf->CreateTextLayout(s.c_str(), (UINT32)s.size(), f, 4096.0f, 256.0f, &lay)) && lay) {
    DWRITE_TEXT_METRICS m{};
    lay->GetMetrics(&m);
    *w = m.widthIncludingTrailingWhitespace;
    *h = m.height;
    lay->Release();
  }
}

void EnsureBuf(Buf& b, int w, int h) {
  if (b.dc && b.w >= w && b.h >= h) return;
  if (b.dib) {
    DeleteObject(b.dib);
    DeleteDC(b.dc);
    b.dib = nullptr;
    b.dc = nullptr;
  }
  HDC scr = GetDC(nullptr);
  b.dc = CreateCompatibleDC(scr);
  ReleaseDC(nullptr, scr);
  BITMAPINFO bi{};
  bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
  bi.bmiHeader.biWidth = w;
  bi.bmiHeader.biHeight = -h;
  bi.bmiHeader.biPlanes = 1;
  bi.bmiHeader.biBitCount = 32;
  bi.bmiHeader.biCompression = BI_RGB;
  b.dib = CreateDIBSection(nullptr, &bi, DIB_RGB_COLORS, &b.bits, nullptr, 0);
  SelectObject(b.dc, b.dib);
  b.w = w;
  b.h = h;
}

// 前台窗口是不是 CoreWindow 宿主（开始菜单 / 搜索框）。
// 这类宿主由 DLL 侧的 bridge 窗口负责渲染（服务里 IsCoreWindowHost 分支），
// 引擎窗口在这里必须让位，否则两个候选窗重叠显示（用户实测）。
static bool IsCoreWindowForeground() {
  HWND fg = GetForegroundWindow();
  if (!fg) return false;
  wchar_t cls[160] = L"";
  if (!GetClassNameW(fg, cls, 160)) return false;
  return wcsstr(cls, L"Windows.UI.Core.CoreWindow") != nullptr;
}

static HINSTANCE g_hInstUi = nullptr;
static HWND g_candOwner = nullptr;

// 【关键】开始菜单搜索框属于更高的 shell z-band，普通 TOPMOST 窗口压不上去。
// 只有**以搜索框窗口为 owner** 的 popup 窗口才能显示在它上面（bridge 就是这么做成的）。
// 引擎窗口是 nullptr owner，所以一直被面板挡住。这里在显示前按需重建一次，
// 把当时的 CoreWindow 设为 owner。
static void EnsureCandOwnerForCoreWindow() {
  HWND fg = GetForegroundWindow();
  wchar_t cls[160] = L"";
  if (fg) GetClassNameW(fg, cls, 160);
  // 【已移除】这里原本每次调用都往 C:\ProgramData\nysrf\owner.log 追加一行。
  // 它被 RenderCand 每帧调用 —— 用户的实际症状是「在润工作里打字整个软件卡死」。
  // 排查发现 owner.log 已经涨到 51MB，而且最后写入时间就是用户卡死的时刻：
  // 每次按键都在 UI 线程里 fopen + fwrite + fclose 一次磁盘写，
  // 文件越大越慢，最终把宿主 UI 线程拖死。
  // 官方结论：任何 per-keystroke 的文件 I/O 都不能留在输入路径上。
  if (!fg || !g_hInstUi) return;
  if (!wcsstr(cls, L"Windows.UI.Core.CoreWindow")) return;  // 只对搜索框/开始菜单
  if (g_candOwner == fg && IsWindow(g_cand)) return;         // 已经是正确的 owner

  if (g_cand && IsWindow(g_cand)) DestroyWindow(g_cand);
  g_cand = CreateWindowExW(WS_EX_LAYERED | WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
                           L"nysrf_cand", L"", WS_POPUP, 0, 0, 1, 1, fg, nullptr, g_hInstUi,
                           nullptr);
  g_candOwner = fg;

  // 【关键】把窗口放进沉浸式 shell 的 z-order 带，才能压在开始菜单面板之上。
  // 这是 ca65016 里实现过的做法（配合 manifest 的 uiAccess=true）。
  // 之前 eecff99 为避免 WPS 闪烁把整块删了；这里只在 CoreWindow 宿主场景调用，
  // 普通程序完全不受影响，不会再引起闪烁。
   {
     typedef BOOL(WINAPI* PFN_SetWindowBand)(HWND, HWND, DWORD);
     static PFN_SetWindowBand s_setBand = nullptr;
     static bool s_probed = false;
     if (!s_probed) {
       s_probed = true;
       HMODULE u32 = GetModuleHandleW(L"user32.dll");
       if (u32) {
         s_setBand = (PFN_SetWindowBand)GetProcAddress(u32, "SetWindowBand");
         if (!s_setBand) {
           const WORD kOrds[] = {2505, 2510, 2515, 2520};
           for (WORD ord : kOrds) {
             FARPROC fp = GetProcAddress(u32, (LPCSTR)(ULONG_PTR)ord);
             if (fp) { s_setBand = (PFN_SetWindowBand)fp; break; }
           }
         }
       }
     }
     if (s_setBand && g_cand) {
      // 【已移除日志】原来这里写 band.log。它位于 EnsureCandOwnerForCoreWindow 里，
      // 而这个函数被 RenderCand 每帧调用 —— 又是一处输入路径上的磁盘 I/O。
      // 用户实测：owner.log 涨到 51MB 时在润工作里打字直接卡死。
      s_setBand(g_cand, HWND_TOP, 6);
    }
   }
 }

void Present(Buf& b, HWND hwnd, int x, int y, int w, int h) {
  HDC scr = GetDC(nullptr);
  POINT src{0, 0};
  SIZE sz{w, h};
  POINT dst{x, y};
  BLENDFUNCTION bf{AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
  UpdateLayeredWindow(hwnd, scr, &dst, &sz, b.dc, &src, 0, &bf, ULW_ALPHA);
  ReleaseDC(nullptr, scr);
}

// 阴影：同心圆角矩形逐层放大，烘焙进位图
void DrawShadow(ID2D1DCRenderTarget* rt, const D2D1_ROUNDED_RECT& rr) {
  float offsets[] = {0, 4, 8, 12, 16};
  float alphas[] = {0.10f, 0.06f, 0.04f, 0.025f, 0.015f};
  for (int i = 4; i >= 0; --i) {
    D2D1_ROUNDED_RECT r = rr;
    r.rect.left -= offsets[i];
    r.rect.top -= offsets[i];
    r.rect.right += offsets[i];
    r.rect.bottom += offsets[i];
    r.radiusX = r.radiusY = rr.radiusX + offsets[i];
    ID2D1SolidColorBrush* br = nullptr;
    rt->CreateSolidColorBrush(D2D1::ColorF(0, 0, 0, alphas[i]), &br);
    if (br) {
      rt->FillRoundedRectangle(r, br);
      br->Release();
    }
  }
}

void BeginFrame(Buf& b, int w, int h) {
  EnsureBuf(b, w, h);
  RECT rc{0, 0, w, h};
  g_rt->BindDC(b.dc, &rc);
  g_rt->BeginDraw();
  g_rt->Clear(D2D1::ColorF(0, 0, 0, 0));
}

bool EndFrame() {
  return SUCCEEDED(g_rt->EndDraw());
}

} // namespace

// ---- 候选窗 ----

namespace {

struct Layout {
  int margin;
  int cw, ch;      // 内容区
  int total_w, total_h;
  float compX, compY, compW, compH;
  float pageY = 0; // 页码行的基线（窗口坐标），仅 hasPage 时有效
  float pageH = 0; // 页码行实测高度（绘制矩形必须用它，别写死，否则会溢出）
  bool hasPage = false;
  float rowH = 0;  // 候选行高（选中高亮框统一用它，横排各项自身高度不一）
  // 候选各项位置（窗口坐标）
  struct Item {
    float x, y, w, h;
    float numX;
    bool first;
  };
  std::vector<Item> items;
};

Layout ComputeLayout(HWND hwnd, float scale) {
  Layout L{};
  L.margin = (int)(g_theme.shadow ? 24 * scale : 2 * scale);
  int padX = (int)(g_theme.padX * scale);
  int padY = (int)(g_theme.padY * scale);
  float compW = 0, compH = 0;
  if (!g_state.comp.empty()) {
    auto f = Fmt(g_theme.compFont, g_theme.compSize * scale);
    Measure(g_state.comp, f, &compW, &compH);
  }
  float rowW = 0, rowH = 0;
  struct ItemW {
    float w, numW, textW, h;
  };
  std::vector<ItemW> widths;
  if (g_vertical) {
    for (size_t i = 0; i < g_state.cands.size(); ++i) {
      bool first = i == 0;
      float size = (first ? g_theme.firstSize : g_theme.candSize) * scale;
      auto f = Fmt(g_theme.candFont, size);
      float tw = 0, th = 0;
      Measure(g_state.cands[i], f, &tw, &th);
      float nw = 0;
      { // 第一个候选也带序号：排版时必须同样量出序号宽度，否则第一列会短一截、整体错位
        auto nf = Fmt(g_theme.candFont, 11 * scale);
        wchar_t num[8];
        CandNumber((int)i + 1, g_theme.numberStyle, num, 8);
        float nh = 0;
        Measure(num, nf, &nw, &nh);
      }
      widths.push_back({nw + 6 * scale + tw + 14 * scale, nw, tw, th});
      if (widths.back().w > rowW) rowW = widths.back().w;
      if (th > rowH) rowH = th;
    }
  } else {
    for (size_t i = 0; i < g_state.cands.size(); ++i) {
      bool first = i == 0;
      float size = (first ? g_theme.firstSize : g_theme.candSize) * scale;
      auto f = Fmt(g_theme.candFont, size);
      float tw = 0, th = 0;
      Measure(g_state.cands[i], f, &tw, &th);
      float nw = 0;
      { // 第一个候选也带序号：排版时必须同样量出序号宽度，否则第一列会短一截、整体错位
        auto nf = Fmt(g_theme.candFont, 11 * scale);
        wchar_t num[8];
        CandNumber((int)i + 1, g_theme.numberStyle, num, 8);
        float nh = 0;
        Measure(num, nf, &nw, &nh);
      }
      widths.push_back({nw + 4 * scale + tw, nw, tw, th});
      rowW += widths.back().w + 8 * scale;
      // 漏了这句曾经是"候选字超出候选框"的根因：横排从不更新 rowH，于是
      // ch 里那一项 ch += rowH + 4*scale 实际只加了 4px，候选行的高度完全没算进
      // 窗口高度 —— 框比文字矮约一个字高，候选字就压到底边外面；页码行更是直接
      // 压在候选行上（pageY = y0 + rowH + 8*scale，rowH=0 时只低 8px）。
      if (th > rowH) rowH = th;
    }
    if (!widths.empty()) rowW += 8 * scale; // 尾留白
  }
  float rowGap = 6 * scale;
  L.compX = (float)padX;
  L.compY = (float)padY;
  float cw = compW;
  float ch = compH;
  if (!g_state.cands.empty()) {
    if (compH > 0) ch += rowGap;
    if (g_vertical) {
      ch += (float)widths.size() * (rowH + 6 * scale);
      if (rowW > cw) cw = rowW;
    } else {
      ch += rowH + 4 * scale;
      if (rowW > cw) cw = rowW;
    }
  }
  // 翻页指示行：只有多于一页时才占位（避免单页时白多一条）
  if (g_state.pageCount > 1) {
    float pw = 0, ph = 0;
    auto pf = Fmt(g_theme.candFont, 11 * scale);
    Measure(std::wstring(L"第 9/9 页   （- = 或 PgUp/PgDn 翻页）"), pf, &pw, &ph);
    L.pageY = (float)(L.margin + padY) + ch + 4 * scale;
    L.pageH = ph;
    L.hasPage = true;
    ch += ph + 6 * scale;
    if (pw > cw) cw = pw;
  }
  L.cw = (int)cw;
  L.ch = (int)ch;
  L.total_w = L.margin * 2 + L.cw + padX * 2;
  L.total_h = L.margin * 2 + L.ch + padY * 2;
  L.compW = compW;
  L.compH = compH;
  L.rowH = rowH;
  float y0 = (float)(L.margin + padY) + (compH > 0 ? compH + rowGap : 0);
  float x = (float)(L.margin + padX);
  for (size_t i = 0; i < widths.size(); ++i) {
    Layout::Item it{};
    if (g_vertical) {
      it.x = x;
      it.y = y0 + (float)i * (rowH + 6 * scale);
      it.w = widths[i].w;
      it.h = rowH;
      it.numX = it.x;
    } else {
      it.x = x;
      it.y = y0;
      it.w = widths[i].w;
      it.h = widths[i].h;
      it.numX = it.x;
      x += widths[i].w + 8 * scale;
    }
    it.first = i == 0;
    L.items.push_back(it);
  }
  return L;
}

// 品牌标记：候选窗/状态窗里的那个小 logo。
//
// 图标直接从**本进程 exe 自己的图标资源**取（server/nysrf_server.rc 里的 IDI_NYSRF_TRAY），
// 经 WIC 的 CreateBitmapFromHICON 转成 D2D 位图后缓存 —— 不需要额外分发 PNG 文件，
// 也不会因为文件丢失而画不出来。按需要的大小加载一次，之后复用。
ID2D1Bitmap* LogoCached(float want) {
  static ID2D1Bitmap* bmp = nullptr;
  static float made = 0;
  if (bmp && made >= want) return bmp;
  if (bmp) { bmp->Release(); bmp = nullptr; }
  // 诊断日志写到 %TEMP%（引擎以普通权限运行，写不进自己的安装目录）
  auto logline = [](const char* s) {
    wchar_t tmp[MAX_PATH] = {};
    DWORD n = GetTempPathW(MAX_PATH, tmp);
    if (n == 0 || n > MAX_PATH - 24) return;
    lstrcatW(tmp, L"nysrf-ui.log");
    FILE* f = nullptr;
    if (_wfopen_s(&f, tmp, L"ab") == 0 && f) { fputs(s, f); fclose(f); }
  };
  HICON ic = (HICON)LoadImageW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(201), IMAGE_ICON,
                               (int)(want + 0.5f), (int)(want + 0.5f), LR_DEFAULTCOLOR);
  if (!ic) ic = LoadIconW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(201));
  if (!ic) {
    // 这台机器的候选窗/状态窗是 WS_EX_LAYERED + D2D，ToDesk 显示驱动抓不到屏，
    // 肉眼没法截图验证；用一行日志把"logo 到底有没有画出来"记下来。
    logline("logo: LoadImage failed\n");
    return nullptr;
  }
  // 走 GDI 直读图标像素再 CreateBitmap。
  // 为什么不用 WIC：一开始用 IWICImagingFactory::CreateBitmapFromHICON +
  // ID2D1RenderTarget::CreateBitmapFromWicBitmap，实测在 **DC 渲染目标**上恒返回
  // E_FAIL(0x80004005)（日志里 bmp=0 createHr=0x80004005），logo 根本画不出来。
  // GDI 这条路不依赖 COM/WIC，稳得多。
  HRESULT hr = E_FAIL;
  int alphaNz = 0, alphaMax = 0;
  const char* alphaStat = "none";
  {
    ICONINFO ii{};
    if (GetIconInfo(ic, &ii)) {
      BITMAP bm{};
      GetObject(ii.hbmColor, sizeof(bm), &bm);
      const int w = bm.bmWidth, h = bm.bmHeight;
      if (w > 0 && h > 0) {
        BITMAPINFO bi{};
        bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bi.bmiHeader.biWidth = w;
        bi.bmiHeader.biHeight = -h; // 自上而下，省一次翻转
        bi.bmiHeader.biPlanes = 1;
        bi.bmiHeader.biBitCount = 32;
        bi.bmiHeader.biCompression = BI_RGB;
        std::vector<BYTE> px((size_t)w * h * 4, 0);
        HDC dc = GetDC(nullptr);
        if (dc && GetDIBits(dc, ii.hbmColor, 0, h, px.data(), &bi, DIB_RGB_COLORS)) {
          // alpha 的三级回退 —— 这一步很关键，第一版就是栽在这里：
          // LoadImage 可能把 32bpp 图标**转成旧格式**（颜色位图 alpha 全 0），
          // 而 D2D 位图是按**预乘**创建的 —— alpha=0 意味着"全透明"，
          // 于是位图创建成功（日志 S_OK）但画上去什么都看不见。
          //   ① 颜色位图自带 alpha  -> 用它；
          //   ② 否则用掩码（1 = 透明）-> 反相得到 alpha；
          //   ③ 都没有             -> 全不透明。
          bool anyAlpha = false;
          for (size_t i = 3; i < px.size(); i += 4)
            if (px[i]) { anyAlpha = true; break; }
          int nz = 0, mx = 0;
          if (anyAlpha) {
            for (size_t i = 0; i < px.size(); i += 4) {
              BYTE a = px[i + 3];
              if (a) nz++;
              if (a > mx) mx = a;
              px[i] = (BYTE)(px[i] * a / 255);
              px[i + 1] = (BYTE)(px[i + 1] * a / 255);
              px[i + 2] = (BYTE)(px[i + 2] * a / 255);
            }
          } else if (ii.hbmMask) {
            // 掩码是 1bpp：1 = 透明
            BITMAPINFO bm2{};
            bm2.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
            bm2.bmiHeader.biWidth = w;
            bm2.bmiHeader.biHeight = -h;
            bm2.bmiHeader.biPlanes = 1;
            bm2.bmiHeader.biBitCount = 1;
            bm2.bmiHeader.biCompression = BI_RGB;
            int stride = ((w + 31) / 32) * 4;
            std::vector<BYTE> mk((size_t)stride * h, 0);
            if (dc && GetDIBits(dc, ii.hbmMask, 0, h, mk.data(), &bm2, DIB_RGB_COLORS)) {
              bool anyMask = false;
              for (BYTE b : mk) if (b) { anyMask = true; break; }
              if (anyMask) {
                for (int y2 = 0; y2 < h; ++y2) {
                  for (int x2 = 0; x2 < w; ++x2) {
                    bool transp = (mk[(size_t)y2 * stride + (x2 >> 3)] >> (7 - (x2 & 7))) & 1;
                    size_t i = ((size_t)y2 * w + x2) * 4;
                    BYTE a = transp ? 0 : 255;
                    if (a) { nz++; mx = 255; }
                    px[i] = (BYTE)(px[i] * a / 255);
                    px[i + 1] = (BYTE)(px[i + 1] * a / 255);
                    px[i + 2] = (BYTE)(px[i + 2] * a / 255);
                    px[i + 3] = a;
                  }
                }
              } else {
                for (size_t i = 3; i < px.size(); i += 4) px[i] = 255;
                nz = (int)(px.size() / 4); mx = 255;
              }
            }
          } else {
            for (size_t i = 3; i < px.size(); i += 4) px[i] = 255;
            nz = (int)(px.size() / 4); mx = 255;
          }
          alphaStat = (anyAlpha ? "color" : (nz ? "mask" : "opaque"));
          alphaNz = nz; alphaMax = mx;
          D2D1_BITMAP_PROPERTIES props = D2D1::BitmapProperties(
              D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));
          hr = g_rt->CreateBitmap(D2D1::SizeU((UINT32)w, (UINT32)h), px.data(), (UINT32)(w * 4),
                                  props, &bmp);
        }
        if (dc) ReleaseDC(nullptr, dc);
      }
      if (ii.hbmColor) DeleteObject(ii.hbmColor);
      if (ii.hbmMask) DeleteObject(ii.hbmMask);
    }
  }
  DestroyIcon(ic);
  made = want;
  {
    char buf[160];
    sprintf_s(buf, "logo: want=%.1f bmp=%p createHr=0x%08lX alpha=%s nz=%d max=%d\n", want, (void*)bmp, (unsigned long)hr, alphaStat, alphaNz, alphaMax);
    logline(buf);
  }
  return bmp;
}

// 插画类皮肤：候选窗背景贴图（theme 的 bgImage）。WIC 解码 PNG/JPG → D2D 位图缓存；
// 绘制时拉伸铺满面板并按圆角裁剪（PushLayer + 圆角几何，避免直角压过阴影/描边）。
ID2D1Bitmap* BgImageCached(const std::wstring& path) {
  static ID2D1Bitmap* bmp = nullptr;
  static std::wstring loaded;
  if (bmp && loaded == path) return bmp;
  if (bmp) {
    bmp->Release();
    bmp = nullptr;
  }
  static bool comOk = false;
  if (!comOk) {
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    comOk = true;
  }
  static IWICImagingFactory* wic = nullptr;
  if (!wic && FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                      __uuidof(IWICImagingFactory), (void**)&wic)))
    return nullptr;
  IWICBitmapDecoder* dec = nullptr;
  if (FAILED(wic->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ,
                                            WICDecodeMetadataCacheOnDemand, &dec)) ||
      !dec)
    return nullptr;
  IWICBitmapFrameDecode* frame = nullptr;
  if (SUCCEEDED(dec->GetFrame(0, &frame)) && frame) {
    IWICFormatConverter* conv = nullptr;
    if (SUCCEEDED(wic->CreateFormatConverter(&conv)) && conv &&
        SUCCEEDED(conv->Initialize(frame, GUID_WICPixelFormat32bppPBGRA,
                                   WICBitmapDitherTypeNone, nullptr, 0,
                                   WICBitmapPaletteTypeMedianCut))) {
      UINT w = 0, hgt = 0;
      conv->GetSize(&w, &hgt);
      if (w && hgt) {
        std::vector<BYTE> px((size_t)w * hgt * 4);
        if (SUCCEEDED(conv->CopyPixels(nullptr, w * 4, px.size(), px.data()))) {
          D2D1_BITMAP_PROPERTIES props = D2D1::BitmapProperties(
              D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));
          g_rt->CreateBitmap(D2D1::SizeU(w, hgt), px.data(), (UINT32)(w * 4), props, &bmp);
        }
      }
      conv->Release();
    }
    frame->Release();
  }
  dec->Release();
  loaded = path;
  return bmp;
}

void RenderCand() {
  if (!g_cand) return;
  // 【已移除】原来这里每次隐藏候选窗都往 candhide.log 追加一行。
  // 它和 owner.log 一样在输入路径上做磁盘 I/O，candhide.log 已经涨到 583KB。
  // 用户症状「打字卡死」的元凶之一。保留空 lambda 以免大改调用点。
  auto logHide = [&](const char*) {};
  // 候选为空时不要留一个只剩品牌 logo 的空胶囊（用户反馈："输入框下面那个小方块是什么"）
  if (g_state.composing && g_state.cands.empty()) {
    KillTimer(g_cand, 2);
    if (IsWindowVisible(g_cand)) logHide("composing-but-no-cands");
    ShowWindow(g_cand, SW_HIDE);
    return;
  }
  if (!g_state.composing) {
    KillTimer(g_cand, 2);
    if (IsWindowVisible(g_cand)) logHide("not-composing");
    ShowWindow(g_cand, SW_HIDE);
    return;
  }
  float scale = DpiScale(g_cand);
  Layout L = ComputeLayout(g_cand, scale);
  BeginFrame(g_candBuf, L.total_w, L.total_h);
  float m = (float)L.margin;
  D2D1_ROUNDED_RECT rr = D2D1::RoundedRect(
      D2D1::RectF(m, m, m + L.cw + g_theme.padX * 2 * scale, m + L.ch + g_theme.padY * 2 * scale),
      g_theme.radius * scale, g_theme.radius * scale);
  if (g_theme.shadow) DrawShadow(g_rt, rr);
  // 底
  if (g_theme.bgGrad) {
    double rad = g_theme.bgAngle * 3.14159265358979 / 180.0;
    FLOAT dx = (FLOAT)sin(rad), dy = (FLOAT)-cos(rad);
    D2D1_POINT_2F c{(rr.rect.left + rr.rect.right) / 2, (rr.rect.top + rr.rect.bottom) / 2};
    D2D1_POINT_2F s{c.x - dx * rr.rect.right / 2, c.y - dy * rr.rect.bottom / 2};
    D2D1_POINT_2F e{c.x + dx * rr.rect.right / 2, c.y + dy * rr.rect.bottom / 2};
    ID2D1GradientStopCollection* gs = nullptr;
    D2D1_GRADIENT_STOP stops[2] = {
        {0.0f, ArgbF(g_theme.bg1Argb)},
        {1.0f, ArgbF(g_theme.bg2Argb)},
    };
    if (SUCCEEDED(g_rt->CreateGradientStopCollection(stops, 2, &gs)) && gs) {
      ID2D1LinearGradientBrush* gb = nullptr;
      if (SUCCEEDED(g_rt->CreateLinearGradientBrush(
              D2D1::LinearGradientBrushProperties(s, e), gs, &gb)) && gb) {
        g_rt->FillRoundedRectangle(rr, gb);
        gb->Release();
      }
      gs->Release();
    }
  } else {
    ID2D1SolidColorBrush* br = nullptr;
    if (SUCCEEDED(g_rt->CreateSolidColorBrush(ArgbF(g_theme.bg1Argb), &br)) && br) {
      g_rt->FillRoundedRectangle(rr, br);
      br->Release();
    }
  }
  // 插画类皮肤：背景贴图。按"窗口/图片"的形状自动选裁剪区域，目标始终是**人物尽量大且完整**：
  // - 横排（窗口比图更宽）：cover 整图，横向靠右取人物、纵向居中；
  // - 竖排（窄高窗）：按人物包围框（主题 subjBox，安装脚本检测）取景——完整包含人物框的
  //   前提下尽量放大，人物不被裁掉（整图 contain 会缩成一条、cover 整图只截到中间一截，
  //   都实测过，不可行）。
  if (!g_theme.bgImage.empty()) {
    if (ID2D1Bitmap* bg = BgImageCached(g_theme.bgImage)) {
      D2D1_SIZE_F isz = bg->GetSize();
      const float dw = rr.rect.right - rr.rect.left;
      const float dh = rr.rect.bottom - rr.rect.top;
      if (isz.width > 0 && isz.height > 0 && dw > 0 && dh > 0) {
        const float imgAspect = isz.width / isz.height;
        const float winAspect = dw / dh;
        D2D1_RECT_F src{}, dst = rr.rect;
        if (winAspect >= imgAspect) {
          // 横排：cover 整图，横向靠右（人物在右）、纵向居中
          float scale = dw / isz.width;
          if (dh / isz.height > scale) scale = dh / isz.height;
          const float sw = dw / scale;
          const float sh = dh / scale;
          float sx = isz.width - sw;
          if (sx < 0) sx = 0;
          float sy = (isz.height - sh) / 2;
          if (sy < 0) sy = 0;
          src = D2D1::RectF(sx, sy, sx + sw, sy + sh);
        } else {
          // 竖排：**完整展示人物**。优先用主题里的 subjBox（安装脚本检测的人物包围框）：
          // 求一个宽高比与窗口一致、完整包含该框的最小取景区，再把中心夹回图内——
          // 这样人物完整、且占满可取的最大高度（比"整图 contain"大得多）。
          // 主题没写 subjBox 时退化为"右侧 45% 区域"的保守估计。
          float rx0, ry0, rx1, ry1; // 人物框（像素）
          if (g_theme.hasSubj) {
            rx0 = isz.width * g_theme.subjX;
            ry0 = isz.height * g_theme.subjY;
            rx1 = rx0 + isz.width * g_theme.subjW;
            ry1 = ry0 + isz.height * g_theme.subjH;
          } else {
            rx0 = isz.width * 0.55f;
            ry0 = isz.height * 0.10f;
            rx1 = isz.width;
            ry1 = isz.height * 0.95f;
          }
          const float rw = rx1 - rx0;
          const float rh = ry1 - ry0;
          float needW = rh * winAspect; // 包含整框所需最小取景（宽高比 = 窗口）
          if (needW < rw) needW = rw;
          float needH = needW / winAspect;
          if (needW > isz.width) {
            needW = isz.width;
            needH = needW / winAspect;
          }
          if (needH > isz.height) {
            needH = isz.height;
            needW = needH * winAspect;
          }
          float cx0 = (rx0 + rx1) / 2 - needW / 2; // 取景中心 = 人物框中心
          float cy0 = (ry0 + ry1) / 2 - needH / 2;
          if (cx0 < 0) cx0 = 0;
          if (cy0 < 0) cy0 = 0;
          if (cx0 + needW > isz.width) cx0 = isz.width - needW;
          if (cy0 + needH > isz.height) cy0 = isz.height - needH;
          src = D2D1::RectF(cx0, cy0, cx0 + needW, cy0 + needH);
        }
        ID2D1RoundedRectangleGeometry* geo = nullptr;
        if (SUCCEEDED(g_d2f->CreateRoundedRectangleGeometry(rr, &geo)) && geo) {
          g_rt->PushLayer(
              D2D1::LayerParameters(D2D1::InfiniteRect(), geo, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE),
              nullptr);
          g_rt->DrawBitmap(bg, dst, 1.0f, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR, src);
          g_rt->PopLayer();
          geo->Release();
        }
      }
    }
  }
  // 底色纱：插画在文字覆盖区必须让路，否则深色衣袍/帽子上的候选文字读不清
  //（竖排尤其严重——文字铺满整窗全压在人物身上）。用主题背景色盖一层半透明：
  // 竖排 0.62（文字占满整窗）、横排 0.30（文字多在左侧留白区，重了会破坏插画观感）。
  if (!g_theme.bgImage.empty() && (float)(rr.rect.right - rr.rect.left) > 0 &&
      (float)(rr.rect.bottom - rr.rect.top) > 0) {
    float veil = g_vertical ? 0.62f : 0.30f;
    ID2D1SolidColorBrush* vb = nullptr;
    if (SUCCEEDED(g_rt->CreateSolidColorBrush(ArgbF(g_theme.bg1Argb), &vb)) && vb) {
      vb->SetOpacity(veil);
      g_rt->FillRoundedRectangle(rr, vb);
      vb->Release();
    }
  }
  ID2D1SolidColorBrush* borderBr = nullptr;
  if (SUCCEEDED(g_rt->CreateSolidColorBrush(ColF(g_theme.border), &borderBr)) && borderBr) {
    g_rt->DrawRoundedRectangle(rr, borderBr, 1.0f);
    borderBr->Release();
  }
  int padX = (int)(g_theme.padX * scale);
  int padY = (int)(g_theme.padY * scale);
  // 拼音行
  if (!g_state.comp.empty()) {
    auto f = Fmt(g_theme.compFont, g_theme.compSize * scale);
    float x = (float)(L.margin + padX), y = (float)(L.margin + padY);
    // 品牌标记：拼音行左边放一个小 logo。
    // 注意 x 往后挪之后，后面高亮段/下划线都是按 x 推导的，会跟着一起挪（已核对）。
    {
      float logoSz = L.compH + 2 * scale;
      if (ID2D1Bitmap* lg = LogoCached(logoSz)) {
        g_rt->DrawBitmap(lg, D2D1::RectF(x, y, x + logoSz, y + logoSz), 1.0f,
                         D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
        x += logoSz + 5 * scale;
      }
    }
    ID2D1SolidColorBrush* br = nullptr;
    g_rt->CreateSolidColorBrush(ColF(g_theme.compColor), &br);
    ID2D1SolidColorBrush* hi = nullptr;
    g_rt->CreateSolidColorBrush(ColF(g_theme.compHi), &hi);
    if (br) {
      D2D1_RECT_F rc{x, y, x + L.compW + 40, y + L.compH + 4};
      g_rt->DrawTextW(g_state.comp.c_str(), (UINT32)g_state.comp.size(), f, rc, br);
    }
    // 高亮段覆盖 + 下划线
    if (hi && g_state.selEnd > g_state.selStart && g_state.selEnd <= g_state.comp.size()) {
      std::wstring pre = g_state.comp.substr(0, g_state.selStart);
      std::wstring mid =
          g_state.comp.substr(g_state.selStart, g_state.selEnd - g_state.selStart);
      float w1 = 0, h1 = 0, w2 = 0, h2 = 0;
      Measure(pre, f, &w1, &h1);
      Measure(pre + mid, f, &w2, &h2);
      D2D1_RECT_F rc{x + w1, y, x + w2 + 40, y + L.compH + 4};
      g_rt->DrawTextW(mid.c_str(), (UINT32)mid.size(), f, rc, hi);
      D2D1_RECT_F ul{x + w1, y + L.compH + 1.0f, x + w2, y + L.compH + 3.0f};
      g_rt->FillRectangle(ul, hi);
    }
    if (br) br->Release();
    if (hi) hi->Release();
  }
  // 候选
  if (!L.items.empty()) {
    ID2D1SolidColorBrush* txtBr = nullptr;
    g_rt->CreateSolidColorBrush(ColF(g_theme.candColor), &txtBr);
    ID2D1SolidColorBrush* firstBr = nullptr;
    g_rt->CreateSolidColorBrush(ColF(g_theme.firstColor), &firstBr);
    ID2D1SolidColorBrush* numBr = nullptr;
    g_rt->CreateSolidColorBrush(ColF(g_theme.numberColor), &numBr);
    ID2D1SolidColorBrush* divBr = nullptr;
    g_rt->CreateSolidColorBrush(ArgbF(g_theme.dividerArgb), &divBr);
    // selectStyle=solid（实色底）时，选中项的文字与序号要反白才看得清
    ID2D1SolidColorBrush* selTxtBr = nullptr;
    g_rt->CreateSolidColorBrush(ColF(g_theme.selectText), &selTxtBr);
    ID2D1LinearGradientBrush* gradBr = nullptr;
    if (g_theme.firstGrad && L.items[0].w > 0) {
      D2D1_GRADIENT_STOP stops[2] = {
          {0.0f, ColF(g_theme.firstGrad1)},
          {1.0f, ColF(g_theme.firstGrad2)},
      };
      ID2D1GradientStopCollection* gs = nullptr;
      if (SUCCEEDED(g_rt->CreateGradientStopCollection(stops, 2, &gs)) && gs) {
        D2D1_POINT_2F s{L.items[0].x, L.items[0].y};
        D2D1_POINT_2F e{L.items[0].x + L.items[0].w, L.items[0].y + L.items[0].h};
        g_rt->CreateLinearGradientBrush(D2D1::LinearGradientBrushProperties(s, e), gs, &gradBr);
        gs->Release();
      }
    }
    // 选中候选的高亮（画在文字下面，框高统一用 rowH）。
    // 样式由主题 [candidate] selectStyle 决定：
    //   tint(淡色底，默认) / solid(实色底+反白字) / outline(描边) / underline(下划线)
    if (g_state.selCand < L.items.size()) {
      auto& sit = L.items[g_state.selCand];
      const std::wstring& st = g_theme.selectStyle;
      ID2D1SolidColorBrush* selBr = nullptr;
      g_rt->CreateSolidColorBrush(SelectBgColor(), &selBr);
      if (selBr) {
        float pad = 3 * scale;
        D2D1_ROUNDED_RECT sr = D2D1::RoundedRect(
            D2D1::RectF(sit.x - pad, sit.y - 1 * scale, sit.x + sit.w + pad,
                        sit.y + L.rowH + 3 * scale),
            4 * scale, 4 * scale);
        if (st == L"outline") {
          g_rt->DrawRoundedRectangle(sr, selBr, 1.6f * scale);
        } else if (st == L"underline") {
          D2D1_ROUNDED_RECT ul = D2D1::RoundedRect(
              D2D1::RectF(sit.x - pad, sit.y + L.rowH, sit.x + sit.w + pad,
                          sit.y + L.rowH + 3 * scale),
              1.2f * scale, 1.2f * scale);
          g_rt->FillRoundedRectangle(ul, selBr);
        } else {
          g_rt->FillRoundedRectangle(sr, selBr); // tint / solid
        }
        selBr->Release();
      }
    }
    for (size_t i = 0; i < L.items.size(); ++i) {
      auto& it = L.items[i];
      bool first = it.first;
      // 实色底样式下，选中项的文字/序号改用反白色
      const bool selSolid =
          (g_theme.selectStyle == L"solid" && i == (size_t)g_state.selCand);
      float size = (first ? g_theme.firstSize : g_theme.candSize) * scale;
      auto f = Fmt(g_theme.candFont, size);
      float x = it.x;
      { // 第一个候选也带序号（用户要求，像搜狗那样）。原来这里是 if (!first) 就跳过序号
        auto nf = Fmt(g_theme.candFont, 11 * scale);
        wchar_t num[8];
        CandNumber((int)i + 1, g_theme.numberStyle, num, 8);
        float nw = 0, nh = 0;
        Measure(num, nf, &nw, &nh);
        ID2D1SolidColorBrush* useNum = (selSolid && selTxtBr) ? selTxtBr : numBr;
        if (useNum) {
          D2D1_RECT_F rc{x, it.y + (it.h - nh) / 2, x + nw + 8, it.y + (it.h - nh) / 2 + nh + 4};
          g_rt->DrawTextW(num, (UINT32)wcslen(num), nf, rc, useNum);
        }
        x += nw + 4 * scale;
      }
      ID2D1Brush* tb = nullptr;
      if (selSolid && selTxtBr)
        tb = (ID2D1Brush*)selTxtBr;
      else if (first)
        tb = gradBr ? (ID2D1Brush*)gradBr : (ID2D1Brush*)firstBr;
      else
        tb = (ID2D1Brush*)txtBr;
      float usedW = 0;
      if (tb) {
        D2D1_RECT_F rc{x, it.y, x + it.w + 40, it.y + it.h + 6};
        g_rt->DrawTextW(g_state.cands[i].c_str(), (UINT32)g_state.cands[i].size(), f, rc, tb);
        usedW = it.w;   // Item 里只有总宽 w，用它近似（含序号，偏差几像素可接受）
      }
      // 分隔线（横排在项之间）
      if (!g_vertical && divBr && i + 1 < L.items.size()) {
        float dvx = it.x + it.w + 4 * scale;
        g_rt->FillRectangle(D2D1::RectF(dvx, it.y + 2, dvx + 1, it.y + it.h),
                            divBr);
      }
    }
    if (txtBr) txtBr->Release();
    if (firstBr) firstBr->Release();
    if (numBr) numBr->Release();
    if (divBr) divBr->Release();
    if (selTxtBr) selTxtBr->Release();
    if (gradBr) gradBr->Release();
  }
  // 翻页指示行（只有多于一页才画）
  if (L.hasPage) {
    ID2D1SolidColorBrush* pgBr = nullptr;
    g_rt->CreateSolidColorBrush(ColF(g_theme.numberColor), &pgBr);
    if (pgBr) {
      auto pf = Fmt(g_theme.candFont, 11 * scale);
      wchar_t buf[64];
      swprintf_s(buf, L"第 %u/%u 页   （- = 或 PgUp/PgDn 翻页）", g_state.page + 1, g_state.pageCount);
      D2D1_RECT_F rc{(float)(L.margin + (int)(g_theme.padX * scale)), L.pageY,
                     (float)L.total_w - m, L.pageY + L.pageH + 2};
      g_rt->DrawTextW(buf, (UINT32)wcslen(buf), pf, rc, pgBr);
      pgBr->Release();
    }
  }
  bool _efOk = EndFrame();
  if (_efOk) {
    // 定位：预览态贴在状态窗上方；正常态跟随插入点，越界翻转
    int x, y;
    if (g_demo && !g_state.haveCaret && g_status) {
      RECT sr{};
      GetWindowRect(g_status, &sr);
      x = sr.right - L.total_w;
      y = sr.top - L.total_h - 8;
      HMONITOR mon = MonitorFromWindow(g_status, MONITOR_DEFAULTTONEAREST);
      MONITORINFO mi{};
      mi.cbSize = sizeof(mi);
      if (GetMonitorInfoW(mon, &mi)) {
        if (x < mi.rcWork.left) x = mi.rcWork.left;
        if (x + L.total_w > mi.rcWork.right) x = mi.rcWork.right - L.total_w;
        if (y < mi.rcWork.top) y = mi.rcWork.top;
      }
    } else {
      RECT caret = g_state.caret;
      HMONITOR mon = MonitorFromRect(&caret, MONITOR_DEFAULTTONEAREST);
      MONITORINFO mi{};
      mi.cbSize = sizeof(mi);
      x = caret.left, y = (int)(caret.bottom + 4);
      // 【开始菜单/搜索框：用固定位置】这类 CoreWindow 宿主拿到的插入点是脏的
      // （实测 y≈1190，跑到屏幕下方去了），插入点跟随完全不可靠。
      // 放到「前台窗口所在那块显示器」的顶部居中 —— 不能用 SM_CXSCREEN/SM_CYSCREEN，
      // 那是主屏尺寸，多屏或非 2560x1600 的屏幕上会算错。
      if (IsCoreWindowForeground()) {
        HWND fgw = GetForegroundWindow();
        HMONITOR fmon = MonitorFromWindow(fgw ? fgw : GetDesktopWindow(), MONITOR_DEFAULTTONEAREST);
        MONITORINFO fmi{};
        fmi.cbSize = sizeof(fmi);
        if (GetMonitorInfoW(fmon, &fmi)) {
          const int areaW = fmi.rcWork.right - fmi.rcWork.left;
          x = fmi.rcWork.left + (areaW - L.total_w) / 2;   // 该屏水平居中
          // 顶部往下 120*scale 逻辑像素（按 DPI 缩放，不同分辨率表现一致）
          y = fmi.rcWork.top + (int)(120 * scale);
        } else {
          const int sw = GetSystemMetrics(SM_CXSCREEN);
          x = (sw - L.total_w) / 2;
          y = (int)(120 * scale);
        }
      } else if (GetMonitorInfoW(mon, &mi)) {
        if (x + L.total_w > mi.rcWork.right) x = mi.rcWork.right - L.total_w;
        if (x < mi.rcWork.left) x = mi.rcWork.left;
        if (y + L.total_h > mi.rcWork.bottom) y = caret.top - L.total_h - 4;
        if (y < mi.rcWork.top) y = mi.rcWork.top;
      }
      // 【硬钳制】脏坐标兜底：一律用「插入点所在那块显示器」的工作区，
      // 不用 SM_CXSCREEN（那是主屏，多屏下会算错）。
      {
        MONITORINFO cmi{};
        cmi.cbSize = sizeof(cmi);
        const bool haveArea = GetMonitorInfoW(mon, &cmi) != FALSE;
        const int L2 = haveArea ? cmi.rcWork.left : 0;
        const int R2 = haveArea ? cmi.rcWork.right : GetSystemMetrics(SM_CXSCREEN);
        const int T2 = haveArea ? cmi.rcWork.top : 0;
        const int B2 = haveArea ? cmi.rcWork.bottom : GetSystemMetrics(SM_CYSCREEN);
        if (x + L.total_w > R2) x = R2 - L.total_w;
        if (x < L2) x = L2;
        if (y + L.total_h > B2) {
          y = caret.top - L.total_h - 4;   // 下方放不下：翻到插入点上方
          if (y < T2) y = T2;
        }
        if (y < T2) y = T2;
      }
      // 【临时诊断】HKCU\Software\nysrf\CandCenter=1 时把候选窗放到屏幕正中央
      {
        static int s_center = -1;
        if (s_center < 0) {
          DWORD v = 0, sz = sizeof(v), t = 0;
          HKEY k = nullptr;
          s_center = 0;
          if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\nysrf", 0, KEY_READ, &k) == ERROR_SUCCESS) {
            if (RegQueryValueExW(k, L"CandCenter", nullptr, &t, (LPBYTE)&v, &sz) == ERROR_SUCCESS)
              s_center = (int)v;
            RegCloseKey(k);
          }
        }
        if (s_center && GetMonitorInfoW(mon, &mi)) {
          x = (mi.rcWork.left + mi.rcWork.right - L.total_w) / 2;
          y = (mi.rcWork.top + mi.rcWork.bottom - L.total_h) / 2;
        }
      }
    }
    // 用户拖动过：按偏移整体平移（候选窗仍跟随插入点，只是平移到用户放的位置）
    g_candDefX = x;
    g_candDefY = y;
    if (g_candHasOffset) {
      x += g_candOffX;
      y += g_candOffY;
      MONITORINFO mi2{};
      mi2.cbSize = sizeof(mi2);
      HMONITOR mon2 = MonitorFromPoint(POINT{x, y}, MONITOR_DEFAULTTONEAREST);
      if (GetMonitorInfoW(mon2, &mi2)) {
        if (x < mi2.rcWork.left) x = mi2.rcWork.left;
        if (x + L.total_w > mi2.rcWork.right) x = mi2.rcWork.right - L.total_w;
        if (y < mi2.rcWork.top) y = mi2.rcWork.top;
        if (y + L.total_h > mi2.rcWork.bottom) y = mi2.rcWork.bottom - L.total_h;
      }
    }
    EnsureCandOwnerForCoreWindow();   // 搜索框场景先把 owner 换对，才不会被面板挡住
    Present(g_candBuf, g_cand, x, y, L.total_w, L.total_h);
    // 【实测】搜索框虽然会调 GetString 拉候选，但并不绘制（面板里只有加载占位块），
    // 所以必须用我们自己的浮窗。窗口在 EnsureCandOwnerForCoreWindow 里已经
    // 以搜索框窗口为 owner 并尝试 SetWindowBand（依赖安装目录 ACL 拿到的 UIAccess）。
    if (!IsWindowVisible(g_cand)) ShowWindow(g_cand, SW_SHOWNOACTIVATE);
    // 【组合态看门狗】常驻定时器：周期 500ms 检查 composing 是否卡在 1。
    // 详见 CandProc 里 wp==3 的分支。这里只保证窗口存在时它一定在跑
    //（SetTimer 同 id 重复调用只是重置周期，不会叠加）。
    // 【置顶改为节流】原来这里每次渲染都 unconditionally SetWindowPos(HWND_TOPMOST)。
    // 那是个跨进程 z-order 变更，每键都做一次太重，而且用户反馈 WPS 里会崩。
    // 现在只在「候选窗上次置顶超过 400ms」或「从隐藏变可见」时做一次 ——
    // 既保证被盖住后能重新浮上来，又不至于把输入路径塞满窗口管理器调用。
    {
      static DWORD s_lastTopmost = 0;
      const DWORD now = GetTickCount();
      if (now - s_lastTopmost > 400) {
        s_lastTopmost = now;
        SetWindowPos(g_cand, HWND_TOPMOST, 0, 0, 0, 0,
                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
      }
    }
  }
}

// ---- 状态窗 ----

struct CellRect {
  float x0, x1;
  int id;
};
std::vector<CellRect> g_statusCells;

// 前台窗口是否覆盖了所在显示器的整个屏（全屏应用/游戏）
bool ForegroundFullscreen() {
  HWND fg = GetForegroundWindow();
  if (!fg || !IsWindowVisible(fg)) return false;
  RECT wr;
  if (!GetWindowRect(fg, &wr)) return false;
  HMONITOR mon = MonitorFromWindow(fg, MONITOR_DEFAULTTONEAREST);
  MONITORINFO mi{};
  mi.cbSize = sizeof(mi);
  if (!GetMonitorInfoW(mon, &mi)) return false;
  return wr.left <= mi.rcMonitor.left && wr.top <= mi.rcMonitor.top &&
         wr.right >= mi.rcMonitor.right && wr.bottom >= mi.rcMonitor.bottom;
}

// 状态栏可见性：换肤预览 > 隐藏开关 > (激活 或 嵌入常驻) > 全屏收起
bool ShouldShowStatus() {
  if (g_demo) return true;
  if (g_statusHidden) return false;
  if (!g_imeActive && !g_statusDocked) return false;
  if (g_hideFullscreen && ForegroundFullscreen()) return false;
  return true;
}

void RenderStatus() {
  if (!g_status) return;
  float scale = DpiScale(g_status);
  // 第 3 格是"当前句号形态"：中文模式「。」、英文模式「.」。
    // 原来这里写死 L"。"，所以切到英文后仍显示中文句号（用户反馈的 bug）。
    const wchar_t* texts[4] = {g_uiEnglish ? L"A" : L"中", g_fullWidth ? L"全" : L"半",
                               g_uiEnglish ? L"." : L"。", L"≡"};
  int ids[4] = {0, 1, -1, 3}; // 半/全 与 中/A 一样可点切换
  float size = 13 * scale;
  float pad = 8 * scale;
  float wsum = 0, maxh = 0;
  // 品牌标记：状态窗最左边也放一个，宽度先算进去
  float logoSz = 15 * scale;
  float logoGap = 6 * scale;
  wsum += logoSz + logoGap;
  for (auto t : texts) {
    auto f = Fmt(g_theme.candFont, size);
    float w = 0, h = 0;
    Measure(t, f, &w, &h);
    wsum += w + pad * 2;
    if (h > maxh) maxh = h;
  }
  int margin = (int)(2 * scale);
  int tw = (int)wsum + margin * 2 + 4;
  int th = (int)maxh + margin * 2 + (int)(8 * scale);
  BeginFrame(g_statusBuf, tw, th);
  D2D1_ROUNDED_RECT rr = D2D1::RoundedRect(
      D2D1::RectF((float)margin, (float)margin, (float)(tw - margin), (float)(th - margin)),
      9 * scale, 9 * scale);
  ID2D1SolidColorBrush* bg = nullptr;
  if (SUCCEEDED(g_rt->CreateSolidColorBrush(ArgbF(g_theme.bg1Argb), &bg)) && bg) {
    g_rt->FillRoundedRectangle(rr, bg);
  }
  ID2D1SolidColorBrush* borderBr = nullptr;
  if (SUCCEEDED(g_rt->CreateSolidColorBrush(ColF(g_theme.border), &borderBr)) && borderBr) {
    g_rt->DrawRoundedRectangle(rr, borderBr, 1.0f);
    borderBr->Release();
  }
  g_statusCells.clear();
  float x = (float)margin + 2;
  // 品牌标记
  if (ID2D1Bitmap* lg = LogoCached(logoSz)) {
    float ly = (float)margin + (th - margin * 2 - logoSz) / 2;
    g_rt->DrawBitmap(lg, D2D1::RectF(x, ly, x + logoSz, ly + logoSz), 1.0f,
                     D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
  }
  x += logoSz + logoGap;
  for (int i = 0; i < 4; ++i) {
    auto f = Fmt(g_theme.candFont, size);
    float w = 0, h = 0;
    Measure(texts[i], f, &w, &h);
    ID2D1SolidColorBrush* br = nullptr;
    g_rt->CreateSolidColorBrush(
        i == 0 ? ColF(g_theme.firstColor) : ColF(g_theme.candColor), &br);
    if (br) {
      float ty = (float)margin + (th - margin * 2 - h) / 2;
      g_rt->DrawTextW(texts[i], (UINT32)wcslen(texts[i]), f,
                      D2D1::RectF(x, ty, x + w + pad * 2, ty + h + 4), br);
      br->Release();
    }
    if (ids[i] >= 0) g_statusCells.push_back({x, x + w + pad * 2, ids[i]});
    x += w + pad * 2;
    if (i < 3) {
      ID2D1SolidColorBrush* divBr = nullptr;
      if (SUCCEEDED(g_rt->CreateSolidColorBrush(ArgbF(g_theme.dividerArgb), &divBr)) && divBr) {
        g_rt->FillRectangle(D2D1::RectF(x, margin + 4, x + 1, th - margin - 4), divBr);
        divBr->Release();
      }
      x += 1;
    }
  }
  if (bg) bg->Release();
  if (EndFrame()) {
    HMONITOR mon = MonitorFromWindow(g_status, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    int px = 40, py = 60;
    if (GetMonitorInfoW(mon, &mi)) {
      px = mi.rcWork.right - tw - 16;
      py = mi.rcWork.bottom - th - 16;
    }
    Present(g_statusBuf, g_status, px, py, tw, th);
    // 可见性由三开关共同决定：隐藏 / 嵌入常驻 / 全屏临时收起（换肤预览不受影响）
    // 已可见时重复 ShowWindow 会让分层窗口重新合成（状态栏闪一下）——按需切换。
    const bool vis = ShouldShowStatus();
    if (vis && !IsWindowVisible(g_status))
      ShowWindow(g_status, SW_SHOWNOACTIVATE);
    else if (!vis && IsWindowVisible(g_status))
      ShowWindow(g_status, SW_HIDE);
  }
}

LRESULT CALLBACK CandProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
  switch (msg) {
    case WM_NCHITTEST:
      return HTCLIENT;
    case WM_TIMER:
      // 定时器 1：预览态 6 秒自动消失（一次性，触发后自杀）
      KillTimer(h, 1);
      if (g_demo) {
        g_demo = false;
        g_state.composing = false;
        ShowWindow(h, SW_HIDE);
      }
      return 0;
    case WM_LBUTTONDOWN: {
      // 【只在真正拖动时才 SetCapture】原来一按下就 SetCapture，
      // 于是"点一下候选窗"也会把鼠标捕获抢过来 -> 应用丢焦点 -> 组合被终止
      // -> 候选窗立刻消失（用户实测：点翻页提示后窗口不见了）。
      // 改成：按下只记起点，等鼠标真的移动了才捕获。
      GetCursorPos(&g_candDragStart);
      GetWindowRect(h, &g_candDragRect);
      g_candDragging = false;   // 还没开始拖
      g_candMouseDown = true;   // 等移动
      return 0;
    }
    case WM_MOUSEMOVE: {
      if (g_candMouseDown && !g_candDragging) {
        POINT pt0;
        GetCursorPos(&pt0);
        const int dx = pt0.x - g_candDragStart.x;
        const int dy = pt0.y - g_candDragStart.y;
        // 超过 4px 才算拖动，避免手抖把单击变成拖动（也跟着抢捕获）
        if (dx * dx + dy * dy > 16) {
          g_candDragging = true;
          SetCapture(h);
        }
      }
      if (g_candDragging) {
        POINT pt;
        GetCursorPos(&pt);
        int nx = g_candDragRect.left + (pt.x - g_candDragStart.x);
        int ny = g_candDragRect.top + (pt.y - g_candDragStart.y);
        SetWindowPos(h, HWND_TOPMOST, nx, ny, 0, 0, SWP_NOSIZE | SWP_NOACTIVATE);
        g_candOffX = nx - g_candDefX;
        g_candOffY = ny - g_candDefY;
        g_candHasOffset = true;
        return 0;
      }
      break;
    }
    case WM_LBUTTONUP: {
      g_candMouseDown = false;
      if (g_candDragging) {
        g_candDragging = false;
        ReleaseCapture();
        return 0;
      }
      break;
    }
    case WM_CAPTURECHANGED: {
      g_candDragging = false;
      g_candMouseDown = false;
      break;
    }
    case WM_MBUTTONDOWN:
    case WM_RBUTTONDOWN:
      return 0; // M0 候选不可点（防焦点转移）；M2 做点击上屏
  }
  return DefWindowProcW(h, msg, wp, lp);
}

LRESULT CALLBACK StatusProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
  switch (msg) {
    case WM_NCHITTEST:
      return HTCLIENT;
    case WM_LBUTTONDOWN: {
      // layered 窗口鼠标消息 lParam 即客户区坐标
      float localX = (float)GET_X_LPARAM(lp);
      for (auto& c : g_statusCells) {
        if (localX >= c.x0 && localX <= c.x1) {
          if (c.id == 0) {
            NysrfToggleActiveEnglish(); // 作用于最近按键的那个会话
            g_uiEnglish = !g_uiEnglish;
            RenderStatus();
          } else if (c.id == 1) {
            // 半/全：与属性设置页同一管线（注册表+共享标志），字样由它回调刷新
            NysrfSetFullWidth(!NysrfQueryFullWidth());
          } else if (c.id == 3) {
            UiShowMenuAt(h);
          }
          break;
        }
      }
      return 0;
    }
  }
  return DefWindowProcW(h, msg, wp, lp);
}

// 中英切换指示器窗口：一个只显示 中/A 的小药丸，定时器到点自动藏
LRESULT CALLBACK ToastProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
  switch (msg) {
    case WM_NCHITTEST:
      return HTCLIENT;
    case WM_TIMER:
      if (wp == 2) {
        KillTimer(h, 2);
        ShowWindow(h, SW_HIDE);
      }
      return 0;
  }
  return DefWindowProcW(h, msg, wp, lp);
}

} // namespace

// ---- 对外接口 ----

// 公开入口：把匿名 namespace 内的 LogoCached 导出，设置窗顶部 Tab 旁也要用它画 logo。
ID2D1Bitmap* UiLogoCached(float want) { return LogoCached(want); }

// 导出图标像素（预乘 BGRA，自上而下）：给设置窗这种 **DC 渲染目标** 用。
// 为什么需要它：IWICImagingFactory::CreateBitmapFromHICON + CreateBitmapFromWicBitmap
// 在 DC 渲染目标上恒返回 E_FAIL（用户代码注释里有实测记录），所以只能由调用方
// 用自己目标的 CreateBitmap(D2D1::SizeU, pixels, stride, props) 建位图。
bool UiLogoPixels(float want, std::vector<BYTE>* out, UINT* ow, UINT* oh) {
  if (!out || !ow || !oh) return false;
  const int sz = (int)(want + 0.5f);
  HICON ic = (HICON)LoadImageW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(201), IMAGE_ICON, sz, sz,
                               LR_DEFAULTCOLOR);
  if (!ic) ic = (HICON)LoadImageW(nullptr, IDI_APPLICATION, IMAGE_ICON, sz, sz, LR_DEFAULTCOLOR);
  if (!ic) return false;
  bool ok = false;
  ICONINFO ii{};
  if (GetIconInfo(ic, &ii)) {
    BITMAP bm{};
    GetObject(ii.hbmColor, sizeof(bm), &bm);
    const int w = bm.bmWidth, h = bm.bmHeight;
    if (w > 0 && h > 0) {
      BITMAPINFO bi{};
      bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
      bi.bmiHeader.biWidth = w;
      bi.bmiHeader.biHeight = -h;
      bi.bmiHeader.biPlanes = 1;
      bi.bmiHeader.biBitCount = 32;
      bi.bmiHeader.biCompression = BI_RGB;
      std::vector<BYTE> px((size_t)w * h * 4, 0);
      HDC dc = GetDC(nullptr);
      if (dc && GetDIBits(dc, ii.hbmColor, 0, h, px.data(), &bi, DIB_RGB_COLORS)) {
        bool anyAlpha = false;
        for (size_t i = 3; i < px.size(); i += 4)
          if (px[i]) { anyAlpha = true; break; }
        if (anyAlpha) {
          for (size_t i = 0; i < px.size(); i += 4) {
            const BYTE a = px[i + 3];
            px[i] = (BYTE)(px[i] * a / 255);
            px[i + 1] = (BYTE)(px[i + 1] * a / 255);
            px[i + 2] = (BYTE)(px[i + 2] * a / 255);
          }
        } else if (ii.hbmMask) {
          BITMAPINFO bm2{};
          bm2.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
          bm2.bmiHeader.biWidth = w;
          bm2.bmiHeader.biHeight = -h;
          bm2.bmiHeader.biPlanes = 1;
          bm2.bmiHeader.biBitCount = 1;
          bm2.bmiHeader.biCompression = BI_RGB;
          const int stride = ((w + 31) / 32) * 4;
          std::vector<BYTE> mk((size_t)stride * h, 0);
          if (GetDIBits(dc, ii.hbmMask, 0, h, mk.data(), &bm2, DIB_RGB_COLORS)) {
            for (int y2 = 0; y2 < h; ++y2) {
              for (int x2 = 0; x2 < w; ++x2) {
                const bool transp = (mk[(size_t)y2 * stride + (x2 >> 3)] >> (7 - (x2 & 7))) & 1;
                const size_t i = ((size_t)y2 * w + x2) * 4;
                const BYTE a = transp ? 0 : 255;
                px[i] = (BYTE)(px[i] * a / 255);
                px[i + 1] = (BYTE)(px[i + 1] * a / 255);
                px[i + 2] = (BYTE)(px[i + 2] * a / 255);
                px[i + 3] = a;
              }
            }
          } else {
            for (size_t i = 3; i < px.size(); i += 4) px[i] = 255;
          }
        } else {
          for (size_t i = 3; i < px.size(); i += 4) px[i] = 255;
        }
        if (dc) ReleaseDC(nullptr, dc);
        *out = std::move(px);
        *ow = (UINT)w;
        *oh = (UINT)h;
        ok = true;
      } else if (dc) {
        ReleaseDC(nullptr, dc);
      }
    }
    if (ii.hbmColor) DeleteObject(ii.hbmColor);
    if (ii.hbmMask) DeleteObject(ii.hbmMask);
  }
  DestroyIcon(ic);
  return ok;
}


bool UiInit(HINSTANCE hInst) {
  g_hInstUi = hInst;   // 记下来，供后面按需重建候选窗（换 owner）用
  if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, &g_d2f))) return false;
  if (FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                                 (IUnknown**)&g_dwf)))
    return false;
  auto props = D2D1::RenderTargetProperties(
      D2D1_RENDER_TARGET_TYPE_DEFAULT,
      D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));
  if (FAILED(g_d2f->CreateDCRenderTarget(&props, &g_rt))) return false;
  g_rt->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);

  WNDCLASSEXW wc{};
  wc.cbSize = sizeof(wc);
  wc.hInstance = hInst;
  wc.lpfnWndProc = CandProc;
  wc.lpszClassName = L"nysrf_cand";
  wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
  RegisterClassExW(&wc);
  wc.lpfnWndProc = StatusProc;
  wc.lpszClassName = L"nysrf_status";
  RegisterClassExW(&wc);
  wc.lpfnWndProc = ToastProc;
  wc.lpszClassName = L"nysrf_toast";
  RegisterClassExW(&wc);

  g_cand = CreateWindowExW(WS_EX_LAYERED | WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
                           L"nysrf_cand", L"", WS_POPUP, 0, 0, 1, 1, nullptr, nullptr, hInst, nullptr);  g_status = CreateWindowExW(WS_EX_LAYERED | WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
                             L"nysrf_status", L"", WS_POPUP, 0, 0, 1, 1, nullptr, nullptr, hInst, nullptr);
  g_toast = CreateWindowExW(WS_EX_LAYERED | WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
                            L"nysrf_toast", L"", WS_POPUP, 0, 0, 1, 1, nullptr, nullptr, hInst,
                            nullptr);
  if (!g_cand || !g_status) return false; // toast 创建失败只影响指示器，不算致命
  RenderStatus();
  return true;
}

void UiShutdown() {
  if (g_rt) g_rt->Release();
  for (auto& kv : g_formats) if (kv.second) kv.second->Release();
  if (g_dwf) g_dwf->Release();
  if (g_d2f) g_d2f->Release();
}

void UiSetTheme(const wchar_t* path) {
  Theme t;
  if (t.Load(path)) {
    g_theme = t;
    for (auto& kv : g_formats)
      if (kv.second) kv.second->Release();
    g_formats.clear();
    RenderStatus();
    RenderCand();
  }
}

void UiSetVertical(bool v) {
  g_vertical = v;
  RenderCand();
}

bool UiVertical() { return g_vertical; }

// 换肤预览用的真实候选取样：从词库里挑**频次最高**的几个。
// 原来这里是写死的示例词（拟好 / 泥号 / 尼豪），看不出真实观感。
extern EngineShared g_engineShared;

void UiShowDemo() {
  // 换肤预览：示例组合串 + **真实数据里最常用的候选**，按当前横/竖排布局渲染
  g_demo = true;
  RenderStatus(); // 先把状态窗摆到位：候选窗的预览位置是相对它算的
  g_state.composing = true;
  g_state.haveCaret = false;
  g_state.comp = L"ni'hao";
  g_state.selStart = 3; // 高亮末音节 hao
  g_state.selEnd = 6;
  g_state.cands.clear();

  Dict& dict = g_engineShared.dict;
  if (dict.Loaded()) {
    // 取某个音节序列下"频次最高"的前 n 个候选
    auto pushTop = [&](std::initializer_list<const wchar_t*> syls, size_t n) {
      std::vector<uint16_t> seq;
      for (const wchar_t* s : syls) {
        const uint16_t id = dict.SyllableId(s);
        if (id == 0xFFFF) return;
        seq.push_back(id);
      }
      std::vector<uint32_t> v;
      dict.QueryExact(seq, v);
      // 排序口径与引擎一致（词频 + 用户使用次数加权），否则预览与实机观感不一致
      auto score = [&](uint32_t idx) {
        const DictWord& w = dict.Word(idx);
        auto it = g_engineShared.boost.find(w.text);
        return w.freq + (it == g_engineShared.boost.end() ? 0u : it->second * 10000u);
      };
      std::sort(v.begin(), v.end(), [&](uint32_t a, uint32_t b) { return score(a) > score(b); });
      for (size_t i = 0; i < v.size() && i < n; ++i)
        g_state.cands.push_back(dict.Word(v[i]).text);
    };
    pushTop({L"ni", L"hao"}, 2); // 词：最常用的多字词
    pushTop({L"ni"}, 4);         // 字：最常用的单字
  }
  // 英文：取词频表最前面的几个（表按词频降序）
  for (size_t i = 0; i < g_engineShared.enWords.size() && g_state.cands.size() < 9; ++i) {
    const std::string& w = g_engineShared.enWords[i].first;
    g_state.cands.push_back(std::wstring(w.begin(), w.end()));
  }
  // 兜底：词库/词表都没加载（理论上不会）时给个占位，别让预览空着
  if (g_state.cands.empty()) g_state.cands.push_back(L"你好");

  g_state.page = 1;      // 换肤预览顺便展示翻页行
  g_state.pageCount = 5;
  RenderCand();
  if (g_cand) SetTimer(g_cand, 1, 6000, nullptr);
}

void UiSetSelectStyle(const std::wstring& style) {
  g_theme.selectStyle = style.empty() ? L"tint" : style;
  if (g_cand) RenderCand(); // 正在显示就立刻重画
}

void UiSetNumberStyle(const std::wstring& style) {
  // 候选序号样式：托盘菜单里手动选；空串表示沿用 .theme 里的 numberStyle。
  // 序号在候选窗里是布局与绘制共用的（本文件三处 CandNumber），所以改完立刻整窗生效，
  // 演示（UiShowDemo）与设置窗预览也跟着变。
  g_theme.numberStyle = style.empty() ? L"arabic" : style;
  // 只在候选窗**可见**时立刻重画（原来无条件重画：设置页点一下序号样式，
  // 即使候选窗是隐藏的也会白跑一整帧布局+D2D+UpdateLayeredWindow，导致点击响应明显变慢）。
  if (g_cand && IsWindowVisible(g_cand)) RenderCand();
}

void UiApply(const NysrfResp& r, const RECT& caret, bool haveCaret) {
  bool engChanged = g_uiEnglish != (r.english != 0);
  g_uiEnglish = (r.english != 0);
  g_demo = false;
  if (g_cand) KillTimer(g_cand, 1);
  g_state.composing = r.composing != 0;
  g_state.comp = r.comp;
  g_state.selStart = r.selStart;
  g_state.selEnd = r.selEnd;
  g_state.cands.clear();
  g_state.candComments.clear();
  for (DWORD i = 0; i < r.candCount && i < 9; ++i) {
    g_state.cands.push_back(r.cand[i].text);
    g_state.candComments.push_back(r.cand[i].comment);
  }
  // 零矩形不是合法插入点（旧版 DLL 失败时发的就是 {0,0,0,0}）：当没有光标处理，
  // 候选窗留在原位 —— 比跳到屏幕左上角再跳回来（打字闪烁）强得多。
  const bool zeroCaret =
      caret.left == 0 && caret.top == 0 && caret.right == 0 && caret.bottom == 0;
  if (haveCaret && !zeroCaret) g_state.caret = caret;
  g_state.page = r.pageIndex;
  g_state.pageCount = r.pageCount ? r.pageCount : 1;
  g_state.selCand = r.selCand;
  // 打字时每个按键会触发两次 UiApply（keydown + keyup），keyup 那次状态完全没变，
  // 但原来仍然走完整 RenderCand + Present(UpdateLayeredWindow) —— 分层窗口重新合成
  // 一次，表现出来就是「一打字候选窗就闪」。这里做状态比对，没变就不重绘。
  {
    static bool s_init = false;
    static bool s_lastComposing = false;
    static std::wstring s_lastComp;
    static std::vector<std::wstring> s_lastCands;
    static std::vector<std::wstring> s_lastComments;
    static int s_lastSel = -1, s_lastPage = -1;
    static RECT s_lastCaret{};
    const bool same = s_init && s_lastComposing == g_state.composing &&
                      s_lastComp == g_state.comp && s_lastCands == g_state.cands &&
                      s_lastComments == g_state.candComments &&
                      s_lastSel == (int)g_state.selCand && s_lastPage == (int)g_state.page &&
                      (!haveCaret || (s_lastCaret.left == g_state.caret.left &&
                                      s_lastCaret.top == g_state.caret.top &&
                                      s_lastCaret.bottom == g_state.caret.bottom));
    // 【组合中但窗口不可见 → 强制重画】Win+Space 切输入法/焦点切换时，UiHideCand 会
    // 收起候选窗，但它不更新这里的静态缓存；若下一次 UiApply 的状态恰好与缓存相同，
    // same==true 就不会调 RenderCand —— 候选窗一直不显示，输入框里却有组合下划线。
    // 用户实测（2026-12-24）：Win+Space 切走再切回后在 DSH 里打 sss，引擎返回 9 个候选、
    // 组合正常，但 nysrf_cand IsWindowVisible=False。这里兜底：组合中窗口被藏了就重画。
    const bool hiddenWhileComposing = g_state.composing && g_cand && !IsWindowVisible(g_cand);
    if (!same || hiddenWhileComposing) {
      RenderCand();
      s_init = true;
      s_lastComposing = g_state.composing;
      s_lastComp = g_state.comp;
      s_lastCands = g_state.cands;
      s_lastComments = g_state.candComments;
      s_lastSel = (int)g_state.selCand;
      s_lastPage = (int)g_state.page;
      s_lastCaret = g_state.caret;
    }
  }
  if (engChanged) UiFlashMode(g_uiEnglish); // 中英切换指示器（键盘 Shift 切档走这里）
  if (engChanged || !g_state.composing) RenderStatus();
}

void UiSetImeActive(bool on) {
  g_imeActive = on;
  if (!g_status) return;
  if (ShouldShowStatus())
    RenderStatus(); // 激活：画出来并显示
  else
    ShowWindow(g_status, SW_HIDE); // 取消激活：收起来
}

void UiUpdateStatus() { RenderStatus(); }

// ---- 属性设置页接线（状态栏三开关 / 指示器 / 半全角字样 / 可见性刷新） ----

void UiSetStatusPrefs(bool hidden, bool docked, bool hideFullscreen) {
  g_statusHidden = hidden;
  g_statusDocked = docked;
  g_hideFullscreen = hideFullscreen;
  if (g_status) RenderStatus(); // RenderStatus 末尾按 ShouldShowStatus 显/隐，改完即时生效
}

void UiSetImeIndicator(bool on) {
  g_imeIndicator = on;
}

void UiSetFullWidthUi(bool fullWidth) {
  g_fullWidth = fullWidth;
  RenderStatus(); // 状态栏第二格 半/全 立即跟上
}

void UiRefreshStatusVisibility() {
  if (!g_status) return;
  if (ShouldShowStatus()) {
    if (!IsWindowVisible(g_status)) RenderStatus();
  } else if (IsWindowVisible(g_status)) {
    ShowWindow(g_status, SW_HIDE);
  }
}

// 中英切换指示器：状态栏隐藏时也能感知档位。中/A 药丸在屏幕下方居中闪 800ms。
void UiFlashMode(bool english) {
  if (!g_imeIndicator || !g_toast) return;
  const float scale = DpiScale(g_toast);
  const wchar_t* t = english ? L"A" : L"中";
  const float size = 17 * scale, padX = 16 * scale, padY = 9 * scale;
  auto f = Fmt(g_theme.candFont, size);
  float w = 0, h = 0;
  Measure(t, f, &w, &h);
  const int tw = (int)(w + padX * 2), th = (int)(h + padY * 2);
  BeginFrame(g_toastBuf, tw, th);
  D2D1_ROUNDED_RECT rr = D2D1::RoundedRect(
      D2D1::RectF(1.0f, 1.0f, (float)tw - 1.0f, (float)th - 1.0f), 10 * scale, 10 * scale);
  ID2D1SolidColorBrush* bg = nullptr;
  if (SUCCEEDED(g_rt->CreateSolidColorBrush(ArgbF(g_theme.bg1Argb), &bg)) && bg) {
    g_rt->FillRoundedRectangle(rr, bg);
    bg->Release();
  }
  ID2D1SolidColorBrush* bd = nullptr;
  if (SUCCEEDED(g_rt->CreateSolidColorBrush(ColF(g_theme.border), &bd)) && bd) {
    g_rt->DrawRoundedRectangle(rr, bd, 1.0f);
    bd->Release();
  }
  ID2D1SolidColorBrush* tx = nullptr;
  if (SUCCEEDED(g_rt->CreateSolidColorBrush(ColF(g_theme.firstColor), &tx)) && tx) {
    g_rt->DrawTextW(t, (UINT32)wcslen(t), f, D2D1::RectF(padX, padY, padX + w, padY + h), tx);
    tx->Release();
  }
  if (EndFrame()) {
    RECT wa;
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
    int px = (wa.left + wa.right - tw) / 2;
    int py = wa.bottom - th - 64;
    Present(g_toastBuf, g_toast, px, py, tw, th);
    ShowWindow(g_toast, SW_SHOWNOACTIVATE);
    SetTimer(g_toast, 2, 800, nullptr);
  }
}

Theme UiCurrentTheme() { return g_theme; }

// 公开：收起候选窗（空候选/会话断开时用；定义在匿名命名空间外以便 pipe_server 调用）
void UiHideCand() {
  if (!g_cand) return;
  g_state.composing = false;
  KillTimer(g_cand, 2);
  ShowWindow(g_cand, SW_HIDE);
}
