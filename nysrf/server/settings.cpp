// 系统设置窗口（外观页）：候选布局 / 皮肤 / 选中高亮 / 英文联想 + 底部实时预览。
// 视觉：浅色桌面设置风（参考主流输入法属性设置版式），强调色跟随当前主题的 firstColor，
// 全部自绘（分层窗口 + Direct2D/DirectWrite），不用原生控件。
// 所有改动即时生效并落注册表，与托盘菜单同一套管线。
#include <windows.h>
#include <strsafe.h>   // A2: wsprintf -> StringCchPrintf
#include <windowsx.h>
#include <d2d1.h>
#include <wincodec.h>
#include <dwrite.h>
#include <map>
#include <string>
#include <vector>
#include "server/symdrag.h"
#include "server/settings.h"
#include "server/numfmt.h"
#include "server/candwindow.h"
#include "server/theme.h"
#include "server/engine.h"
#include "server/capture.h"
#include "server/pipe_server.h" // NysrfQueryEnglish / NysrfSetTraditional 等设置存取
#include "server/update.h"

// 【用户主题目录】%APPDATA%\nysrf\themes —— 与官方 themes\ 分开存放，
// 升级安装时官方目录会被 payload 覆盖，放这里才不会被冲掉；同名时用户主题优先。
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
  if (GetFileAttributesW(p.c_str()) == INVALID_FILE_ATTRIBUTES) return std::wstring();
  return p;
}

#pragma comment(lib, "d2d1.lib")
#pragma comment(lib, "dwrite.lib")

// main.cpp 的状态与应用函数
extern std::vector<std::wstring> g_themeFiles;
extern std::vector<std::wstring> g_themeNames;
extern std::wstring g_themeName;
extern std::wstring g_selectStyle;
extern void ApplyThemeByName(const std::wstring& name);
extern const wchar_t* const kSelectStyles[];
extern EngineShared g_engineShared;

namespace {

const wchar_t kClass[] = L"nysrf_settings";
const COLORREF kText = RGB(51, 51, 51);   // 正文
const COLORREF kLabel = RGB(89, 89, 89);  // 行标签
const COLORREF kMuted = RGB(150, 150, 150);
const COLORREF kLine = RGB(235, 235, 235);

ID2D1Factory* g_d2f = nullptr;
ID2D1DCRenderTarget* g_rt = nullptr;
IDWriteFactory* g_dwf = nullptr;
std::map<std::wstring, IDWriteTextFormat*> g_fmts;

HWND g_wnd = nullptr;
int g_winW = 1180, g_winH = 690;   // 新版外壳：顶部 Tab + 双列卡片，需要更宽的画布

struct Buf {
  HDC dc = nullptr;
  HBITMAP dib = nullptr;
  void* bits = nullptr;
  int w = 0, h = 0;
} g_buf;

// 命中区域（渲染时登记，点击时命中测试）
struct Region {
  RECT rc; // 物理像素（=布局坐标，96 基准）
  int id;
};
std::vector<Region> g_regions;
int g_hover = -1;

// 皮肤卡片数据（打开时从 .theme 文件读色）
struct ThemeCard {
  std::wstring file;
  std::wstring disp;
  DWORD b1 = 0xFFFFFFFF, b2 = 0xFFEAF2EE;
  COLORREF txt = RGB(36, 65, 58);
  std::wstring imgPath; // 插画皮肤的贴图（色卡画缩略图用），空=纯色渐变
  Theme full;           // 该皮肤完整主题（英雄卡候选窗预览用所有配色/字体/高亮样式）
};
std::vector<ThemeCard> g_cards;
bool g_enSuggest = false; // 默认关闭英文联想
bool g_shuangpin = false;   // 双拼输入（小鹤）开关
int g_page = 0;      // 0=外观页 1=输入页 2=属性设置页
int g_skinPage = 0;  // 皮肤色卡当前页（每页 15 款）

// 截图设置（与 capture.cpp 同一套注册表键）
bool g_shotOn = true;     // Screenshot
int g_shotKeyIdx = 0;     // ShotHotkey
bool g_shotSave = true;   // ShotSave
// 输出形态与状态栏设置（引擎/状态栏侧的 setter 即时生效，这里只存 UI 镜像值）
bool g_traditional = false; // Traditional
bool g_fullWidth = false;   // FullWidth
bool g_defaultEn = false;   // DefaultEnglish
bool g_stHide = true;       // StatusHidden（参考图默认开）
bool g_stInd = false;       // ImeIndicator
bool g_stDock = false;      // StatusDocked
bool g_stFs = false;        // HideFullscreen

DWORD RegGetDword(const wchar_t* name, DWORD def) {
  DWORD v = def, cb = sizeof(v);
  if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\nysrf", name, RRF_RT_REG_DWORD, nullptr, &v,
                   &cb) == ERROR_SUCCESS)
    return v;
  return def;
}
void RegSetDword(const wchar_t* name, DWORD v) {
  HKEY hk;
  if (RegCreateKeyW(HKEY_CURRENT_USER, L"Software\\nysrf", &hk) == ERROR_SUCCESS) {
    RegSetValueExW(hk, name, 0, REG_DWORD, (const BYTE*)&v, sizeof(v));
    RegCloseKey(hk);
  }
}
void RegSetStr(const wchar_t* name, const wchar_t* val) {
  HKEY hk;
  if (RegCreateKeyW(HKEY_CURRENT_USER, L"Software\\nysrf", &hk) == ERROR_SUCCESS) {
    RegSetValueExW(hk, name, 0, REG_SZ, (const BYTE*)val, (DWORD)(wcslen(val) + 1) * 2);
    RegCloseKey(hk);
  }
}

D2D1_COLOR_F ColF(COLORREF c, float a = 1.0f) {
  return D2D1::ColorF(GetRValue(c) / 255.0f, GetGValue(c) / 255.0f, GetBValue(c) / 255.0f, a);
}
D2D1_COLOR_F ArgbF(DWORD argb) {
  return D2D1::ColorF(((argb >> 16) & 0xFF) / 255.0f, ((argb >> 8) & 0xFF) / 255.0f,
                      (argb & 0xFF) / 255.0f, ((argb >> 24) & 0xFF) / 255.0f);
}

IDWriteTextFormat* Fmt(float size, COLORREF, DWRITE_FONT_WEIGHT weight = DWRITE_FONT_WEIGHT_NORMAL) {
  // 字体固定雅黑 UI；key 只区分字号+字重（设置窗不随主题字体走，保持设置界面自身的稳定观感）
  wchar_t key[64];
  swprintf_s(key, L"%0.1f|%d", size, (int)weight);
  auto it = g_fmts.find(key);
  if (it != g_fmts.end()) return it->second;
  IDWriteTextFormat* f = nullptr;
  g_dwf->CreateTextFormat(L"Microsoft YaHei UI", nullptr, weight, DWRITE_FONT_STYLE_NORMAL,
                          DWRITE_FONT_STRETCH_NORMAL, size, L"zh-cn", &f);
  if (f) f->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
  g_fmts[key] = f;
  return f;
}

void EnsureBuf(int w, int h) {
  if (g_buf.dc && g_buf.w >= w && g_buf.h >= h) return;
  if (g_buf.dib) {
    DeleteObject(g_buf.dib);
    DeleteDC(g_buf.dc);
    g_buf.dib = nullptr;
    g_buf.dc = nullptr;
  }
  HDC scr = GetDC(nullptr);
  g_buf.dc = CreateCompatibleDC(scr);
  ReleaseDC(nullptr, scr);
  BITMAPINFO bi{};
  bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
  bi.bmiHeader.biWidth = w;
  bi.bmiHeader.biHeight = -h;
  bi.bmiHeader.biPlanes = 1;
  bi.bmiHeader.biBitCount = 32;
  bi.bmiHeader.biCompression = BI_RGB;
  g_buf.dib = CreateDIBSection(nullptr, &bi, DIB_RGB_COLORS, &g_buf.bits, nullptr, 0);
  SelectObject(g_buf.dc, g_buf.dib);
  g_buf.w = w;
  g_buf.h = h;
}

void Present() {
  HDC scr = GetDC(nullptr);
  POINT src{0, 0};
  SIZE sz{g_buf.w, g_buf.h};
  // pptDst 传 NULL：保留窗口当前位置（传 {0,0} 会把窗口每次渲染都拽回屏幕左上角，
  // 居中/用户拖动后的位置全被覆盖）
  BLENDFUNCTION bf{AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
  UpdateLayeredWindow(g_wnd, scr, nullptr, &sz, g_buf.dc, &src, 0, &bf, ULW_ALPHA);
  ReleaseDC(nullptr, scr);
}

void DrawShadow(ID2D1DCRenderTarget* rt, const D2D1_ROUNDED_RECT& rr) {
  float offs[] = {0, 4, 8, 12};
  float als[] = {0.09f, 0.05f, 0.025f, 0.012f};
  for (int i = 3; i >= 0; --i) {
    D2D1_ROUNDED_RECT r = rr;
    r.rect.left -= offs[i];
    r.rect.top -= offs[i];
    r.rect.right += offs[i];
    r.rect.bottom += offs[i];
    r.radiusX = r.radiusY = rr.radiusX + offs[i];
    ID2D1SolidColorBrush* br = nullptr;
    rt->CreateSolidColorBrush(D2D1::ColorF(0, 0, 0, als[i]), &br);
    if (br) {
      rt->FillRoundedRectangle(r, br);
      br->Release();
    }
  }
}

// 设置窗诊断日志（%TEMP%\nysrf-settings.log），定位渲染崩溃用
void SLog(const char* what) {
  char path[MAX_PATH];
  UINT n = GetTempPathA(MAX_PATH, path);
  if (n == 0 || n >= MAX_PATH - 24) return;
  lstrcatA(path, "nysrf-settings.log");
  HANDLE f = CreateFileA(path, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                         OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (f == INVALID_HANDLE_VALUE) return;
  SYSTEMTIME st;
  GetLocalTime(&st);
  char line[256];
  int len = StringCchPrintfA(line, ARRAYSIZE(line), "[%02d:%02d:%02d.%03d] %s\r\n", st.wHour, st.wMinute, st.wSecond,
                      st.wMilliseconds, what);
  DWORD done = 0;
  WriteFile(f, line, (DWORD)len, &done, nullptr);
  CloseHandle(f);
}

// 设置窗用的贴图缓存（与候选窗同一套 WIC 流程，但绑定设置窗自己的 DC 渲染目标）。
// 按 (路径, 目标宽) 缓存多张：53 款主题翻页/悬停时同一帧会连画多张缩略图，
// 单张缓存会导致每帧重解码（实测会卡），且 2000px 原图每张占 4MB 内存。
// 用 WICBitmapScaler 缩到需要的宽度（色卡 208px、预览面板 640px）。
ID2D1Bitmap* PreviewImageCached(const std::wstring& path, UINT maxW) {
  static std::map<std::wstring, ID2D1Bitmap*> cache;
  wchar_t key[512];
  swprintf_s(key, L"%u|%s", maxW, path.c_str());
  auto it = cache.find(key);
  if (it != cache.end()) return it->second;

  ID2D1Bitmap* bmp = nullptr;
  static IWICImagingFactory* wic = nullptr;
  if (!wic && FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                      __uuidof(IWICImagingFactory), (void**)&wic)))
    return nullptr;
  IWICBitmapDecoder* dec = nullptr;
  if (FAILED(wic->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ,
                                            WICDecodeMetadataCacheOnDemand, &dec)) ||
      !dec) {
    cache[key] = nullptr;
    return nullptr;
  }
  IWICBitmapFrameDecode* frame = nullptr;
  if (SUCCEEDED(dec->GetFrame(0, &frame)) && frame) {
    IWICFormatConverter* conv = nullptr;
    if (SUCCEEDED(wic->CreateFormatConverter(&conv)) && conv &&
        SUCCEEDED(conv->Initialize(frame, GUID_WICPixelFormat32bppPBGRA,
                                   WICBitmapDitherTypeNone, nullptr, 0,
                                   WICBitmapPaletteTypeMedianCut))) {
      UINT w = 0, hgt = 0;
      conv->GetSize(&w, &hgt);
      // 按目标宽等比缩小（只缩不放）
      IWICBitmapSource* src = conv;
      IWICBitmapScaler* scaler = nullptr;
      if (w > maxW && maxW > 0 &&
          SUCCEEDED(wic->CreateBitmapScaler(&scaler)) && scaler &&
          SUCCEEDED(scaler->Initialize(conv, maxW, (hgt * maxW / w) ? (hgt * maxW / w) : 1,
                                       WICBitmapInterpolationModeFant))) {
        src = scaler;
        src->GetSize(&w, &hgt);
      }
      if (w && hgt) {
        std::vector<BYTE> px((size_t)w * hgt * 4);
        if (SUCCEEDED(src->CopyPixels(nullptr, w * 4, (UINT)px.size(), px.data()))) {
          D2D1_BITMAP_PROPERTIES props = D2D1::BitmapProperties(
              D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));
          g_rt->CreateBitmap(D2D1::SizeU(w, hgt), px.data(), (UINT32)(w * 4), props, &bmp);
        }
      }
      if (scaler) scaler->Release();
      conv->Release();
    }
    frame->Release();
  }
  dec->Release();
  cache[key] = bmp;
  return bmp;
}



void LoadCards() {  g_cards.clear();
  wchar_t path[MAX_PATH];
  GetModuleFileNameW(nullptr, path, MAX_PATH);
  std::wstring dir = path;
  size_t p = dir.find_last_of(L'\\');
  dir = p == std::wstring::npos ? L"." : dir.substr(0, p);
  for (size_t i = 0; i < g_themeFiles.size(); ++i) {
    ThemeCard c;
    c.file = g_themeFiles[i];
    c.disp = i < g_themeNames.size() ? g_themeNames[i] : g_themeFiles[i];
    Theme t;
    const std::wstring tfile =
        UserThemePath(c.file).empty() ? (dir + L"\\themes\\" + c.file + L".theme") : UserThemePath(c.file);
    if (t.Load(tfile)) {
      c.b1 = t.bg1Argb;
      c.b2 = t.bg2Argb;
      c.txt = t.candColor;
      c.imgPath = t.bgImage;
      c.full = t;
    }
    g_cards.push_back(c);
  }
}


// 主题名在卡片里居中显示：按"显示宽度"截断（中文字宽 1、ASCII 0.55），
// 超出就加省略号。实测 103 套里最长的是「Fluent 云母」(约 5.8 个字宽)，
// 卡片内可用 8 个字宽，正常不会触发，这里只是兜底。
static std::wstring FitThemeName(const std::wstring& s, float maxUnits) {
  float w = 0.0f;
  for (wchar_t c : s) w += (c < 0x2E80 ? 0.55f : 1.0f);
  if (w <= maxUnits) return s;
  std::wstring out;
  float acc = 0.0f;
  for (wchar_t c : s) {
    float cw = (c < 0x2E80 ? 0.55f : 1.0f);
    if (acc + cw > maxUnits - 1.0f) break;
    out.push_back(c);
    acc += cw;
  }
  out += L'\u2026';
  return out;
}

// 卡片底部名称的文字颜色：插画卡有白渐隐条 -> 深色；纯渐变卡按亮度自动选。
static D2D1_COLOR_F ThemeNameColor(const ThemeCard& card) {
  if (!card.imgPath.empty()) return D2D1::ColorF(0x1F / 255.0f, 0x24 / 255.0f, 0x30 / 255.0f, 1.0f);
  const float r = GetRValue(card.b1) / 255.0f;
  const float g = GetGValue(card.b1) / 255.0f;
  const float b = GetBValue(card.b1) / 255.0f;
  const float lum = 0.299f * r + 0.587f * g + 0.114f * b;
  if (lum > 0.62f) return D2D1::ColorF(0x1F / 255.0f, 0x24 / 255.0f, 0x30 / 255.0f, 1.0f);
  return D2D1::ColorF(1.0f, 1.0f, 1.0f, 1.0f);
}

int ThemeCurIndex() {
  for (size_t i = 0; i < g_themeFiles.size(); ++i)
    if (g_themeFiles[i] == g_themeName) return (int)i;
  // 找不到时返回 -1（**不能返回 0**）：返回 0 会把勾选错误地落在第一张卡上，
  // 导致「当前：A / 勾选 B / 预览 C」三处不一致。
  return -1;
}
int SelectCurIndex() {
  for (int i = 0; i < 4; ++i)
    if (g_selectStyle == kSelectStyles[i]) return i;
  return 0;
}

D2D1_COLOR_F Accent() { return ColF(UiCurrentTheme().firstColor); }

// ---- 绘制原语 ----

void FillRound(ID2D1DCRenderTarget* rt, const D2D1_RECT_F& rc, float radius, ID2D1Brush* br) {
  rt->FillRoundedRectangle(D2D1::RoundedRect(rc, radius, radius), br);
}
void DrawRound(ID2D1DCRenderTarget* rt, const D2D1_RECT_F& rc, float radius, float width,
               ID2D1Brush* br) {
  rt->DrawRoundedRectangle(D2D1::RoundedRect(rc, radius, radius), br, width);
}
void GradientRound(ID2D1DCRenderTarget* rt, const D2D1_RECT_F& rc, float radius, DWORD a1,
                   DWORD a2) {
  D2D1_ROUNDED_RECT rr = D2D1::RoundedRect(rc, radius, radius);
  ID2D1GradientStopCollection* gs = nullptr;
  D2D1_GRADIENT_STOP stops[2] = {{0, ArgbF(a1)}, {1, ArgbF(a2)}};
  if (SUCCEEDED(rt->CreateGradientStopCollection(stops, 2, &gs)) && gs) {
    ID2D1LinearGradientBrush* gb = nullptr;
    if (SUCCEEDED(rt->CreateLinearGradientBrush(
            D2D1::LinearGradientBrushProperties(D2D1::Point2F((rc.left + rc.right) / 2, rc.top),
                                                D2D1::Point2F((rc.left + rc.right) / 2, rc.bottom)),
            gs, &gb))) {
      rt->FillRoundedRectangle(rr, gb);
      gb->Release();
    }
    gs->Release();
  }
}
void Text(ID2D1DCRenderTarget* rt, const std::wstring& s, float size, const D2D1_RECT_F& rc,
          const D2D1_COLOR_F& color,
          DWRITE_FONT_WEIGHT weight = DWRITE_FONT_WEIGHT_NORMAL,
          DWRITE_TEXT_ALIGNMENT align = DWRITE_TEXT_ALIGNMENT_LEADING) {
  IDWriteTextFormat* f = Fmt(size, RGB(0, 0, 0), weight);
  if (!f) return;
  f->SetTextAlignment(align);
  f->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
  ID2D1SolidColorBrush* br = nullptr;
  rt->CreateSolidColorBrush(color, &br);
  if (br) {
    rt->DrawTextW(s.c_str(), (UINT32)s.size(), f, rc, br);
    br->Release();
  }
  f->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
  f->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_NEAR);
}

// 圆点单选（选中=强调色实心+白点）
void DrawRadio(ID2D1DCRenderTarget* rt, float x, float y, float d, bool on, const D2D1_COLOR_F& acc,
               float hover) {
  ID2D1SolidColorBrush* ring = nullptr;
  rt->CreateSolidColorBrush(on ? acc : D2D1::ColorF(0xC4C4C4), &ring);
  if (!ring) return;
  rt->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(x + d / 2, y + d / 2), d / 2 - 1, d / 2 - 1), ring,
                  1.6f);
  if (on || hover > 0) {
    ID2D1SolidColorBrush* dot = nullptr;
    rt->CreateSolidColorBrush(on ? acc : D2D1::ColorF(0xC4C4C4, 0.5f), &dot);
    if (dot) {
      float k = on ? d / 2 - 4.5f : d / 2 - 6.5f;
      rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(x + d / 2, y + d / 2), k, k), dot);
      dot->Release();
    }
  }
  ring->Release();
}

// 现代开关
void DrawToggle(ID2D1DCRenderTarget* rt, const D2D1_RECT_F& rc, bool on, const D2D1_COLOR_F& acc) {
  ID2D1SolidColorBrush* br = nullptr;
  // 注意 ColorF 三参构造是 0.0-1.0 浮点：传 0xC8 会溢出成白色（灰开关在白底上隐形）
  rt->CreateSolidColorBrush(on ? acc : D2D1::ColorF(0xC8C8C8), &br);
  if (!br) return;
  float r = (rc.bottom - rc.top) / 2;
  FillRound(rt, rc, r, br);
  float knobD = (rc.bottom - rc.top) - 6;
  float kx = on ? rc.right - knobD / 2 - 3 : rc.left + knobD / 2 + 3;
  ID2D1SolidColorBrush* knob = nullptr;
  rt->CreateSolidColorBrush(D2D1::ColorF(1, 1, 1, 1), &knob);
  if (knob) {
    rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(kx, (rc.top + rc.bottom) / 2), knobD / 2, knobD / 2),
                    knob);
    knob->Release();
  }
  br->Release();
}

// ---- 布局与渲染 ----

// 命中区域 id
enum {
  R_CLOSE = 1,
  R_LAYOUT_H = 10,
  R_LAYOUT_V = 11,
  R_THEME = 100,   // + 卡片下标
  R_SELECT = 300,  // + 样式下标
  R_NUMSTYLE = 340, // + 序号样式下标（阿拉伯/中文/带圈/罗马）
  R_ENSUGGEST = 500,
  R_SHUANGPIN = 560,   // 双拼输入开关
  R_NAV_APP = 600,
  R_NAV_INPUT = 601,
  R_NAV_PROP = 602,
  R_NAV_SYMBOLS = 603,   // 符号面板标签
  R_SYM_BASE = 7000,    // 符号格起始 id（+序号）
  R_SKIN_PREV = 700,
  R_SKIN_NEXT = 701,
  R_SHOT_ENABLE = 800,
  R_SHOT_KEY = 810, // + 快捷键下标（0..2）
  R_SHOT_SAVE = 820,
  R_SIMP = 900,     // 简体
  R_TRAD = 901,     // 繁体
  R_HALF = 910,     // 半角
  R_FULLW = 911,    // 全角
  R_CN = 920,       // 中文
  R_EN = 921,       // 英文
  R_STHIDE = 930,   // 隐藏状态栏
  R_STIND = 940,    // 显示输入法指示器
  R_STDOCK = 950,   // 状态栏嵌入语言栏
  R_STFS = 960,     // 全屏隐藏状态栏
  R_AUTOUPDATE = 970,
  R_CHECKUPDATE = 971,
};

void Render() {
  if (!g_rt) return;
  Theme th = UiCurrentTheme();
  // 设置页强调色统一用设计稿指定的固定蓝 #2E7BF6，不跟随主题（主题可能是橙/绿/粉）
  const D2D1_COLOR_F acc = D2D1::ColorF(0.180f, 0.482f, 0.965f, 1.0f);
  g_regions.clear();

  // 画布尺寸以**真实客户区**为准：进程是 DPI 虚拟化的，按固定 1180x690 画会让
  // 右侧/底部内容落到窗口外（"皮肤卡溢出窗口"的真因；已用 100x100 标尺方块标定，
  // 1 D2D 单位 = 1 物理像素，不存在缩放差）。布局全用 M/PW/CW 等相对量，会自动适配。
  if (g_wnd) {
    RECT crc0{0, 0, 0, 0};
    if (GetClientRect(g_wnd, &crc0) && crc0.right > 240 && crc0.bottom > 180) {
      g_winW = crc0.right;
      g_winH = crc0.bottom;
    }
  }
  EnsureBuf(g_winW, g_winH);
  RECT rc{0, 0, g_winW, g_winH};
  g_rt->BindDC(g_buf.dc, &rc);
  g_rt->BeginDraw();
  g_rt->Clear(D2D1::ColorF(0, 0, 0, 0));

  // ===== 新版外壳（按参考图重构：左侧导航 -> 顶部 Tab 栏 + 内容大卡）=====
  float M = 8, PW = (float)g_winW - M * 2, PH = (float)g_winH - M * 2;
  // ① 页底色（最外层，最暗 #F0F3F7）。整窗用圆角矩形填充，四角保持透明
  //    —— 分层窗口（UpdateLayeredWindow）里透明区域直接镂空，形成"最外层圆角"。
  {
    ID2D1SolidColorBrush* pg = nullptr;
    g_rt->CreateSolidColorBrush(D2D1::ColorF(0.941f, 0.953f, 0.969f, 1.0f), &pg);
    if (pg) {
      FillRound(g_rt, D2D1::RectF(0, 0, (float)g_winW, (float)g_winH), 18.0f, pg);
      pg->Release();
    }
  }
  // ② 顶部 Tab 栏（替代原左侧导航；当前项：胶囊底 + 底部强调色横条）
  //    左端先画 logo（exe 图标），"外观"等 Tab 从 logo 右侧开始。
  {
    const float logoSz = 34.0f, logoPadL = 18.0f;
    // 安全加载：本窗口 WIC 从 exe 图标独立加载（不能用 UiLogoCached 的跨设备位图）
      static ID2D1Bitmap* s_logo = nullptr;
      static ID2D1RenderTarget* s_logoOwner = nullptr;
      if (s_logoOwner != g_rt) {
        s_logoOwner = g_rt;
        s_logo = nullptr;
        std::vector<BYTE> px;
        UINT lw = 0, lh = 0;
        if (UiLogoPixels(logoSz, &px, &lw, &lh) && lw && lh) {
          D2D1_BITMAP_PROPERTIES bp = D2D1::BitmapProperties(
              D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));
          ID2D1Bitmap* bmp = nullptr;
          if (SUCCEEDED(g_rt->CreateBitmap(D2D1::SizeU(lw, lh), px.data(), lw * 4, bp, &bmp)))
            s_logo = bmp;
        }
      }
      if (ID2D1Bitmap* lg = s_logo) {
      const float lx = M + 16, ly = M + 8 + (46.0f - logoSz) / 2.0f;
      D2D1_RECT_F lrc = D2D1::RectF(lx, ly, lx + logoSz, ly + logoSz);
      // logo 是预乘位图，带 alpha：直接 DrawBitmap 即可，圆角由位图自身形状决定
      g_rt->DrawBitmap(lg, lrc);
    }
    struct TabDef {
      const wchar_t* name;
      int id;
      int page;
    };
    TabDef tabs[4] = {{L"外观", R_NAV_APP, 0},
                       {L"英文联想", R_NAV_INPUT, 1},
                       {L"属性设置", R_NAV_PROP, 2},
                       {L"符号", R_NAV_SYMBOLS, 3}};
    float tx = M + 20 + 34.0f + 10.0f; // logo 之后留 10px 间距
    const float ty = M + 8, th = 46;
    for (int i = 0; i < 4; ++i) {
      const std::wstring nm = tabs[i].name;
      const float tw = 40 + (float)nm.size() * 20.0f;
      RECT tr{(int)tx, (int)ty, (int)(tx + tw), (int)(ty + th)};
      g_regions.push_back({tr, tabs[i].id});
      const bool active = g_page == tabs[i].page;
      const bool hov = g_hover == tabs[i].id;
      D2D1_RECT_F trc = D2D1::RectF(tx, ty, tx + tw, ty + th);
      if (active) {
        ID2D1SolidColorBrush* b = nullptr;
        g_rt->CreateSolidColorBrush(D2D1::ColorF(0.918f, 0.949f, 0.996f, 1.0f), &b); // #EAF2FE
        if (b) {
          FillRound(g_rt, trc, 10, b);
          b->Release();
        }
      } else if (hov) {
        ID2D1SolidColorBrush* b = nullptr;
        g_rt->CreateSolidColorBrush(D2D1::ColorF(0.941f, 0.949f, 0.961f, 1.0f), &b);
        if (b) {
          FillRound(g_rt, trc, 10, b);
          b->Release();
        }
      }
      Text(g_rt, tabs[i].name, 18.0f, D2D1::RectF(tx, ty, tx + tw, ty + th),
           active ? acc : ColF(kText),
           active ? DWRITE_FONT_WEIGHT_SEMI_BOLD : DWRITE_FONT_WEIGHT_NORMAL,
           DWRITE_TEXT_ALIGNMENT_CENTER);
      if (active) {
        ID2D1SolidColorBrush* u = nullptr;
        g_rt->CreateSolidColorBrush(acc, &u);
        if (u) {
          FillRound(g_rt,
                    D2D1::RectF(tx + tw * 0.28f, ty + th - 1.0f, tx + tw * 0.72f, ty + th + 2.0f),
                    1.5f, u);
          u->Release();
        }
      }
      tx += tw + 14;
    }
  }
  // 关闭按钮（右上 ×，保持原有位置与行为）
  {
    RECT crc{M + (int)PW - 40, M + 6, M + (int)PW - 8, M + 38};
    g_regions.push_back({crc, R_CLOSE});
    bool hov = g_hover == R_CLOSE;
    ID2D1SolidColorBrush* xb = nullptr;
    g_rt->CreateSolidColorBrush(hov ? D2D1::ColorF(0xE81123) : ColF(kMuted), &xb);
    if (xb) {
      float cx = (crc.left + crc.right) / 2.0f, cy = (crc.top + crc.bottom) / 2.0f;
      g_rt->DrawLine(D2D1::Point2F(cx - 7, cy - 7), D2D1::Point2F(cx + 7, cy + 7), xb, 1.6f);
      g_rt->DrawLine(D2D1::Point2F(cx - 7, cy + 7), D2D1::Point2F(cx + 7, cy - 7), xb, 1.6f);
      xb->Release();
    }
  }
  // ③ 内容大卡（白色圆角 + 阴影）
  {
    D2D1_ROUNDED_RECT card{D2D1::RectF(M + 8, M + 50, M + PW - 8, M + PH - 10), 16, 16};
    DrawShadow(g_rt, card);
    ID2D1SolidColorBrush* wb = nullptr;
    g_rt->CreateSolidColorBrush(D2D1::ColorF(0.969f, 0.976f, 0.980f, 1.0f), &wb); // 中间外层大卡 #F7F9FA
    if (wb) {
      FillRound(g_rt, card.rect, 16, wb);
      wb->Release();
    }
  }
  // ④ 内容列（页面正文仍用 CX/CW 定位，因此会随外壳自动重排）
  float CX = M + 32;
  float CW = PW - 64;

  // ---- 英雄预览卡（期 3）：主题背景 + 居中的「组合串 | 候选」胶囊 ----
  // 设置页统一用固定强调蓝（设计稿指定 #2E7BF6），不跟随主题配色
  const D2D1_COLOR_F kAcc = D2D1::ColorF(0.180f, 0.482f, 0.965f, 1.0f);
  (void)kAcc;
  if (g_page == 0) {
    // 英雄卡预览 = 所选皮肤的**候选窗预览**（与设置窗右下角弹窗样式一致）：
    // 用该皮肤完整主题（g_cards[ci].full）渲染背景 + 组合串 + 候选行 + 序号 + 选中高亮。
    // 不依赖 UiCurrentTheme()（设置进程里可能返回空主题或空白贴图）。
    Theme th;
    {
      const int ci = ThemeCurIndex();
      if (ci >= 0 && ci < (int)g_cards.size())
        th = g_cards[ci].full;   // 完整主题：背景/字体/候选色/高亮样式/序号样式全用所选皮肤
      else
        th = UiCurrentTheme();
      // 选中高亮样式跟随全局 g_selectStyle（用户可在左卡「选中高亮」按钮即时切换，
      // 顶部预览必须同步反映，而不是停留在皮肤文件里的原始样式）
      if (!g_selectStyle.empty()) th.selectStyle = g_selectStyle;
      // 序号样式同理：顶部预览必须反映左卡「序号样式」里的当前选择，
      // 否则只会显示主题文件自带的 numberStyle（切换后预览不变）。
      {
        wchar_t ns[32] = {0};
        DWORD ncb = sizeof(ns);
        if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\nysrf", L"NumberStyle", RRF_RT_REG_SZ,
                         nullptr, ns, &ncb) == ERROR_SUCCESS &&
            ns[0])
          th.numberStyle = ns;
      }
    }
    // .full 可能没加载成功（默认 b1=白色），此处不再专门兜底——bg1Argb 由 full 提供
    const float HX = M + 28, HY = M + 66, HW = PW - 56, HH = 156;
    D2D1_RECT_F hrc = D2D1::RectF(HX, HY, HX + HW, HY + HH);
    // 1px 描边：让卡有边界（DrawShadow 会把整卡填成灰色，不能用在这里）
    {
      ID2D1SolidColorBrush* eb = nullptr;
      g_rt->CreateSolidColorBrush(D2D1::ColorF(0.902f, 0.914f, 0.937f, 1.0f), &eb);
      if (eb) {
        DrawRound(g_rt, hrc, 16, 1.0f, eb);
        eb->Release();
      }
    }
    // 底：先铺主题色（渐变/纯色），有贴图再 cover 裁剪盖上去 —— 整卡即"皮肤背景"
    if (th.bgGrad) {
      D2D1_ROUNDED_RECT rr = D2D1::RoundedRect(hrc, 16, 16);
      ID2D1GradientStopCollection* gs = nullptr;
      D2D1_GRADIENT_STOP stops[2] = {{0, ArgbF(th.bg1Argb)}, {1, ArgbF(th.bg2Argb)}};
      if (SUCCEEDED(g_rt->CreateGradientStopCollection(stops, 2, &gs)) && gs) {
        ID2D1LinearGradientBrush* gb = nullptr;
        if (SUCCEEDED(g_rt->CreateLinearGradientBrush(
                D2D1::LinearGradientBrushProperties(
                    D2D1::Point2F((hrc.left + hrc.right) / 2, hrc.top),
                    D2D1::Point2F((hrc.left + hrc.right) / 2, hrc.bottom)),
                gs, &gb)) &&
            gb) {
          g_rt->FillRoundedRectangle(rr, gb);
          gb->Release();
        }
        gs->Release();
      }
    } else {
      ID2D1SolidColorBrush* b = nullptr;
      g_rt->CreateSolidColorBrush(ArgbF(th.bg1Argb), &b);
      if (b) {
        FillRound(g_rt, hrc, 16, b);
        b->Release();
      }
    }
    if (!th.bgImage.empty()) {
      if (ID2D1Bitmap* bg = PreviewImageCached(th.bgImage, 1200)) {
        D2D1_SIZE_F isz = bg->GetSize();
        if (isz.width > 0 && isz.height > 0) {
          float dw = HW, dh = HH;
          float sc = dw / isz.width;
          if (dh / isz.height > sc) sc = dh / isz.height;
          float sw = dw / sc, sh = dh / sc;
          float sx = (isz.width - sw) / 2, sy = (isz.height - sh) / 2;
          if (sx < 0) sx = 0;
          if (sy < 0) sy = 0;
          ID2D1RoundedRectangleGeometry* geo = nullptr;
          if (SUCCEEDED(g_d2f->CreateRoundedRectangleGeometry(
                  D2D1::RoundedRect(hrc, 12, 12), &geo)) &&
              geo) {
            g_rt->PushLayer(D2D1::LayerParameters(D2D1::InfiniteRect(), geo,
                                                  D2D1_ANTIALIAS_MODE_PER_PRIMITIVE),
                            nullptr);
            g_rt->DrawBitmap(bg, hrc, 1.0f, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR,
                             D2D1::RectF(sx, sy, sx + sw, sy + sh));
            g_rt->PopLayer();
            geo->Release();
          }
        }
      }
    }

    // ── 候选窗内容：组合串 + 横向候选行（第一个候选默认选中）──
    // 内容整体在卡片内垂直居中（卡高156、中心在hrc.top+78，组合串+候选行对称分布）
    const float topY = hrc.top + (HH * 0.247f);
    // 组合串：ni'hao，水平居中显示，用所选皮肤组合字体色
    {
      float compSize = th.compSize > 0 ? th.compSize : 16.0f;
      Text(g_rt, L"ni'hao", compSize,
           D2D1::RectF(hrc.left, topY, hrc.right, topY + compSize * 1.6f),
           ColF(th.compColor), DWRITE_FONT_WEIGHT_SEMI_BOLD,
           DWRITE_TEXT_ALIGNMENT_CENTER);
    }
    // 候选行：第一条"你好"选中（演示选中样式），其余普通候选。
    // 先量出每项宽度，再整行水平居中（与参考图右下角预览一致，避免挤在左侧）。
    static const wchar_t* cands[] = {L"你好", L"号", L"好", L"浩", L"皓", L"hao"};
    const int nCands = 6;
    const float candTop = hrc.top + (HH * 0.587f);
    const float rowH = (th.firstSize > th.candSize ? th.firstSize : th.candSize);
    std::vector<float> itemWs((size_t)nCands, 0.0f);
    float totalW = 0.0f;
    for (int i = 0; i < nCands; ++i) {
      float size = (i == 0) ? (th.firstSize > 0 ? th.firstSize : 16.0f)
                            : (th.candSize > 0 ? th.candSize : 14.0f);
      float w = 0, numW = 0;
      {
        IDWriteTextFormat* mf = Fmt(size, RGB(0,0,0));
        IDWriteTextLayout* lay = nullptr;
        if (mf && SUCCEEDED(g_dwf->CreateTextLayout(cands[i], (UINT32)wcslen(cands[i]), mf, 2000, 120, &lay)) && lay) {
          DWRITE_TEXT_METRICS mm{};
          if (SUCCEEDED(lay->GetMetrics(&mm))) w = mm.widthIncludingTrailingWhitespace;
          lay->Release();
        }
      }
      {
        wchar_t num[8];
        CandNumber(i + 1, th.numberStyle, num, 8);
        IDWriteTextFormat* nf = Fmt(11.0f, RGB(0,0,0));
        IDWriteTextLayout* nl = nullptr;
        if (nf && SUCCEEDED(g_dwf->CreateTextLayout(num, (UINT32)wcslen(num), nf, 40, 40, &nl)) && nl) {
          DWRITE_TEXT_METRICS nm{};
          if (SUCCEEDED(nl->GetMetrics(&nm))) numW = nm.widthIncludingTrailingWhitespace;
          nl->Release();
        }
      }
      itemWs[i] = numW + 4.0f + w;
      totalW += itemWs[i] + 14.0f;
    }
    if (nCands > 0) totalW -= 14.0f; // 去掉最后一项的尾间隔
    float x = (hrc.left + hrc.right) / 2.0f - totalW / 2.0f;
    // 选中背景色（与候选窗 SelectBgColor 同口径）
    D2D1_COLOR_F selBg = ColF(th.firstColor, 0.18f);
    if (th.selectArgb) selBg = ArgbF(th.selectArgb);
    else if (th.selectStyle == L"solid") selBg = ColF(th.firstColor, 1.0f);
    else if (th.selectStyle == L"outline" || th.selectStyle == L"underline")
      selBg = ColF(th.firstColor, 0.85f);

    for (int i = 0; i < nCands; ++i) {
      const bool first = (i == 0);
      const bool selSolid =
          (th.selectStyle == L"solid" && first); // solid 下选中项文字反白
      float size = first ? (th.firstSize > 0 ? th.firstSize : 16.0f)
                         : (th.candSize > 0 ? th.candSize : 14.0f);
      float w = 0, numW = 0;
      {
        IDWriteTextFormat* mf = Fmt(size, RGB(0,0,0));
        IDWriteTextLayout* lay = nullptr;
        if (mf && SUCCEEDED(g_dwf->CreateTextLayout(cands[i], (UINT32)wcslen(cands[i]), mf, 2000, 120, &lay)) && lay) {
          DWRITE_TEXT_METRICS mm{};
          if (SUCCEEDED(lay->GetMetrics(&mm))) w = mm.widthIncludingTrailingWhitespace;
          lay->Release();
        }
      }
      {
        wchar_t num[8];
        CandNumber(i + 1, th.numberStyle, num, 8);
        IDWriteTextFormat* nf = Fmt(11.0f, RGB(0,0,0));
        IDWriteTextLayout* nl = nullptr;
        if (nf && SUCCEEDED(g_dwf->CreateTextLayout(num, (UINT32)wcslen(num), nf, 40, 40, &nl)) && nl) {
          DWRITE_TEXT_METRICS nm{};
          if (SUCCEEDED(nl->GetMetrics(&nm))) numW = nm.widthIncludingTrailingWhitespace;
          nl->Release();
        }
      }
      const float itemW = itemWs[i];
      // 选中高亮（画在文字下）
      if (first) {
        float pad = 4.0f;
        D2D1_RECT_F srr = D2D1::RectF(x - pad, candTop - 4, x + itemW + pad, candTop + rowH + 4);
        if (th.selectStyle == L"outline") {
          ID2D1SolidColorBrush* ob = nullptr;
          g_rt->CreateSolidColorBrush(selBg, &ob);
          if (ob) { DrawRound(g_rt, srr, 5.0f, 1.6f, ob); ob->Release(); }
        } else if (th.selectStyle == L"underline") {
          ID2D1SolidColorBrush* ub = nullptr;
          g_rt->CreateSolidColorBrush(selBg, &ub);
          if (ub) {
            FillRound(g_rt, D2D1::RectF(x - pad, candTop + rowH, x + itemW + pad, candTop + rowH + 3),
                      1.5f, ub);
            ub->Release();
          }
        } else {
          ID2D1SolidColorBrush* fb = nullptr;
          g_rt->CreateSolidColorBrush(selBg, &fb);
          if (fb) { FillRound(g_rt, srr, 5.0f, fb); fb->Release(); }
        }
      }
      // 序号
      {
        wchar_t num[8];
        CandNumber(i + 1, th.numberStyle, num, 8);
        D2D1_COLOR_F numCol = selSolid ? ColF(th.selectText) : ColF(th.numberColor);
        Text(g_rt, num, 11.0f, D2D1::RectF(x, candTop, x + numW + 4, candTop + rowH + 2), numCol);
      }
      // 候选文字
      D2D1_COLOR_F tc = first
                            ? (selSolid ? ColF(th.selectText) : ColF(th.firstColor))
                            : ColF(th.candColor);
      float tx = x + numW + 4.0f;
      IDWriteTextFormat* frm = Fmt(size, RGB(0,0,0));
      ID2D1SolidColorBrush* tb = nullptr;
      if (frm) {
        g_rt->CreateSolidColorBrush(tc, &tb);
        if (tb) {
          g_rt->DrawTextW(cands[i], (UINT32)wcslen(cands[i]), frm,
                          D2D1::RectF(tx, candTop, tx + w + 8, candTop + rowH + 2), tb);
          tb->Release();
        }
      }
      x += itemW + 14.0f;
    }
  }

  if (g_page == 0) {
    // 英雄预览卡占了顶部 130px，页面内容整体下移（PM 即"页面内容原点"）
    const float PM = M + 204;   // 英雄卡与内容卡之间的间距收紧（244 -> 204，约 84px -> 44px）
    // ---- 外观页 ----
    bool vertical = UiVertical();
    // ---- 双列内卡（参考图：左「显示设置 / 选中高亮」+ 右「选择皮肤」）----
    const float COL_GAP = 20;
    const float LEFT_W = (CW - COL_GAP) * 0.38f;
    const float CARD_T2 = PM + 62;
    // 底边用窗口实际高度（历史写法 PM+PH-22 会算到 984，超 770 窗口导致卡片被裁）
    const float CARD_B2 = (float)g_winH - 48;
    auto innerCard = [&](float x, float w) {
      D2D1_ROUNDED_RECT rr{D2D1::RectF(x, CARD_T2, x + w, CARD_B2), 12, 12};
      ID2D1SolidColorBrush* fb = nullptr;
      g_rt->CreateSolidColorBrush(D2D1::ColorF(1, 1, 1, 1), &fb); // 左右内容卡 #FFFFFF
      if (fb) {
        FillRound(g_rt, rr.rect, 12, fb);
        fb->Release();
      }
      ID2D1SolidColorBrush* ob = nullptr;
      g_rt->CreateSolidColorBrush(D2D1::ColorF(0.949f, 0.957f, 0.969f, 1.0f), &ob);
      if (ob) {
        DrawRound(g_rt, rr.rect, 12, 1.0f, ob);
        ob->Release();
      }
    };
    innerCard(CX, LEFT_W);
    innerCard(CX + LEFT_W + COL_GAP, CW - LEFT_W - COL_GAP);
    // 左列坐标留给稍后的「选中高亮」用（中间会把 CX/CW 切到右列画皮肤）
    const float LX = CX, LW = LEFT_W;

    Text(g_rt, L"显示设置", 17.0f,
         D2D1::RectF(LX + 20, PM + 69, LX + 200, PM + 95), ColF(kText),
         DWRITE_FONT_WEIGHT_SEMI_BOLD);
    {
      const float rad = 18; // 大号单选
      struct Opt { const wchar_t* txt; int id; bool on; };
      Opt opts[2] = {{L"横排", R_LAYOUT_H, !vertical},
                     {L"竖列", R_LAYOUT_V, vertical}};
      for (int i = 0; i < 2; ++i) {
        // 横排 / 竖列放在同一行
        RECT rr{(int)(LX + 24 + i * 130), (int)(PM + 118), (int)(LX + 24 + i * 130 + 150),
                (int)(PM + 118 + 36)};
        g_regions.push_back({rr, opts[i].id});
        // 单选圆点与文字垂直居中同线：圆心对齐 rr 垂直中心(高度36)减半径18的一半=9
        DrawRadio(g_rt, (float)rr.left + rad, (float)rr.top + 18 - rad / 2, rad, opts[i].on, acc,
                  g_hover == opts[i].id ? 1 : 0);
        Text(g_rt, opts[i].txt, 14.0f,
             D2D1::RectF((float)rr.left + rad * 2 + 12, (float)rr.top, (float)rr.right,
                         (float)rr.bottom),
             ColF(kText), DWRITE_FONT_WEIGHT_NORMAL, DWRITE_TEXT_ALIGNMENT_LEADING);
      }
    }
    // ---- 从这里开始画右列（皮肤）----
    CX = LX + LEFT_W + COL_GAP;
    CW = CW - LEFT_W - COL_GAP;

    // 标题移入卡片内、与左卡「显示设置」标题对齐（卡片顶 CARD_T2=PM+62，标题在 PM+78）
    Text(g_rt, L"选择皮肤", 17.0f, D2D1::RectF(CX + 12, PM + 78, CX + 200, PM + 104), ColF(kText), DWRITE_FONT_WEIGHT_SEMI_BOLD);
    {
      // 「当前：<全名>」—— 卡片名可能被截断，这里给完整名称兜底
      const int ci = ThemeCurIndex();
      if (ci >= 0 && ci < (int)g_cards.size()) {
        Text(g_rt, L"当前：" + g_cards[ci].disp, 12.0f,
             D2D1::RectF(CX + 120, PM + 78, CX + CW - 12, PM + 104), ColF(kMuted),
             DWRITE_FONT_WEIGHT_NORMAL, DWRITE_TEXT_ALIGNMENT_TRAILING);
      }
    }
    // 网格与预览容器统一相对右卡水平居中：左右留白相等
    const float gridX0 = CX + (CW - 498) / 2.0f; // 网格左缘
    const float gridX1 = gridX0 + 498;           // 网格右缘
    const float padT = 10, padB = 10;
    const float sidePad = 36;                    // 容器相对右卡左右留白（左右相等）
    // 预览区容器 div（#F7F9FA 浅灰圆角底）：把 5×3 皮肤网格包在其内，与右侧纯白卡片分隔
    {
      D2D1_RECT_F cdiv = D2D1::RectF(CX + sidePad, PM + 136 - padT,
                                     CX + CW - sidePad, PM + 136 + 276 + padB);
      ID2D1SolidColorBrush* cf = nullptr;
      // 参考图「皮肤卡外侧浅灰容器」：比最外层大卡 #F7F9FA 略深一档，让白卡缩略图浮起来
      g_rt->CreateSolidColorBrush(D2D1::ColorF(0.969f, 0.976f, 0.980f, 1.0f), &cf);
      if (cf) {
        FillRound(g_rt, cdiv, 12, cf);
        cf->Release();
      }
      ID2D1SolidColorBrush* cb = nullptr;
      g_rt->CreateSolidColorBrush(D2D1::ColorF(0.925f, 0.933f, 0.945f, 1.0f), &cb);
      if (cb) {
        DrawRound(g_rt, cdiv, 12, 1.0f, cb);
        cb->Release();
      }
    }
    {
      const float cardH = 84, gap = 12, cardW = 90;   // 5 列 * (90+12) = 498；3 行 * (84+12) = 276
      const int perPage = 15; // 5 列 × 3 行
      const int total = (int)g_cards.size();
      int pages = (total + perPage - 1) / perPage;
      if (pages < 1) pages = 1;
      if (g_skinPage >= pages) g_skinPage = pages - 1;
      if (g_skinPage < 0) g_skinPage = 0;
      const int base = g_skinPage * perPage;
      for (int k = 0; k < perPage && base + k < total; ++k) {
        int i = base + k;
        int col = k % 5, row = k / 5;
        RECT cr{(int)(gridX0 + col * (cardW + gap)), (int)(PM + 136 + row * (cardH + gap)),
                (int)(gridX0 + col * (cardW + gap) + cardW),
                (int)(PM + 136 + row * (cardH + gap) + cardH)};
        int id = (int)(R_THEME + k);
        g_regions.push_back({cr, id});
        const int curIdx = ThemeCurIndex();
        const bool cur = (curIdx >= 0 && i == curIdx);
        bool hov = g_hover == id;
        D2D1_RECT_F rc2{(float)cr.left, (float)cr.top, (float)cr.right, (float)cr.bottom};
        GradientRound(g_rt, rc2, 8, g_cards[i].b1, g_cards[i].b2);
        // 插画皮肤：色卡里直接显示贴图缩略图（否则用户看不出插画长什么样）
        if (!g_cards[i].imgPath.empty()) {
          if (ID2D1Bitmap* thumb = PreviewImageCached(g_cards[i].imgPath, (UINT)(cardW * 2))) {
            D2D1_SIZE_F isz = thumb->GetSize();
            float dw = rc2.right - rc2.left, dh = rc2.bottom - rc2.top;
            if (isz.width > 0 && isz.height > 0) {
              float scale = dw / isz.width;
              if (dh / isz.height > scale) scale = dh / isz.height;
              float sw = dw / scale, sh = dh / scale;
              float sx = isz.width - sw;
              if (sx < 0) sx = 0;
              float sy = (isz.height - sh) / 2;
              if (sy < 0) sy = 0;
              D2D1_ROUNDED_RECT trr = D2D1::RoundedRect(rc2, 8, 8);
              ID2D1RoundedRectangleGeometry* tg = nullptr;
              if (SUCCEEDED(g_d2f->CreateRoundedRectangleGeometry(trr, &tg)) && tg) {
                g_rt->PushLayer(D2D1::LayerParameters(D2D1::InfiniteRect(), tg,
                                                      D2D1_ANTIALIAS_MODE_PER_PRIMITIVE),
                                nullptr);
                g_rt->DrawBitmap(thumb, rc2, 1.0f, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR,
                                 D2D1::RectF(sx, sy, sx + sw, sy + sh));
                g_rt->PopLayer();
                tg->Release();
              }
              // 底部浅色渐隐条：让名字在插画上也读得清
              ID2D1GradientStopCollection* gs = nullptr;
              D2D1_GRADIENT_STOP stops[2] = {
                  {0.0f, D2D1::ColorF(1, 1, 1, 0)},
                  {1.0f, D2D1::ColorF(1, 1, 1, 0.85f)},
              };
              if (SUCCEEDED(g_rt->CreateGradientStopCollection(stops, 2, &gs)) && gs) {
                ID2D1LinearGradientBrush* gb = nullptr;
                if (SUCCEEDED(g_rt->CreateLinearGradientBrush(
                        D2D1::LinearGradientBrushProperties(
                            D2D1::Point2F(rc2.left, rc2.bottom - 22),
                            D2D1::Point2F(rc2.left, rc2.bottom)),
                        gs, &gb))) {
                  g_rt->FillRoundedRectangle(D2D1::RoundedRect(rc2, 8, 8), gb);
                  gb->Release();
                }
                gs->Release();
              }
            }
          }
        }
        // 卡片内底部：主题名（10px，居中，复用插画的 22px 白渐隐条）
        {
          const std::wstring nm = FitThemeName(g_cards[i].disp, 8.0f);
          D2D1_RECT_F nrc{(float)cr.left + 3, (float)cr.bottom - 21,
                          (float)cr.right - 3, (float)cr.bottom - 2};
          const D2D1_COLOR_F ncol = cur ? kAcc : ThemeNameColor(g_cards[i]);
          Text(g_rt, nm, 10.0f, nrc, ncol,
               cur ? DWRITE_FONT_WEIGHT_SEMI_BOLD : DWRITE_FONT_WEIGHT_NORMAL,
               DWRITE_TEXT_ALIGNMENT_CENTER);
        }
        // 卡片：一整块主题色填充。
        // 插画背景贴图上面已画；中间不再画候选框横线。
        ID2D1SolidColorBrush* ob = nullptr;
        if (cur)
          g_rt->CreateSolidColorBrush(kAcc, &ob);
        else if (hov)
          g_rt->CreateSolidColorBrush(D2D1::ColorF(0.6f, 0.6f, 0.6f, 0.9f), &ob);
        if (ob) {
          DrawRound(g_rt, rc2, 8, cur ? 2.2f : 1.2f, ob);
          ob->Release();
        }
        if (cur) {
          float cx = rc2.left + 12, cy = rc2.top + 12, r = 7;
          ID2D1SolidColorBrush* cb = nullptr;
          g_rt->CreateSolidColorBrush(kAcc, &cb);
          if (cb) {
            g_rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), r, r), cb);
            cb->Release();
          }
          ID2D1SolidColorBrush* wb = nullptr;
          g_rt->CreateSolidColorBrush(D2D1::ColorF(1, 1, 1, 1), &wb);
          if (wb) {
            g_rt->DrawLine(D2D1::Point2F(cx - 3, cy), D2D1::Point2F(cx - 1, cy + 3), wb, 1.8f);
            g_rt->DrawLine(D2D1::Point2F(cx - 1, cy + 3), D2D1::Point2F(cx + 3.5f, cy - 2.5f), wb,
                           1.8f);
            wb->Release();
          }
        }
      }
      // 翻页箭头：放在皮肤网格区域**内侧左右两边**、垂直居中（参考图交互）。
      // 默认纤细线性箭头、无底色，hover 时才淡入极浅半透明圆形底 + 加深。
      // 翻页箭头：贴近皮肤预览**容器**左右边沿、垂直居中（参考图交互）。
      // 默认纤细线性箭头、无底色，hover 时才淡入极浅半透明圆形底 + 加深。
      // 容器 x:[CX+sidePad, CX+CW-sidePad], y:[PM+136-10, PM+136+276+10]。
      // 箭头常驻（参考图里是常驻控件）：只有一页时也显示，只是置灰且不可点。
      {
        const bool canPrev = g_skinPage > 0;
        const bool canNext = g_skinPage + 1 < pages;
        const float boxL = CX + sidePad, boxR = CX + CW - sidePad;
        const float gridCy = PM + 136 + 276 / 2.0f;
        const float arw = 36, av = 10; // 箭头按钮 36px，容器内沿留 10px
        RECT prevR{(int)(boxL + av), (int)(gridCy - arw / 2 - 1),
                   (int)(boxL + av + arw), (int)(gridCy + arw / 2 - 1)};
        RECT nextR{(int)(boxR - av - arw), (int)(gridCy - arw / 2 - 1),
                   (int)(boxR - av), (int)(gridCy + arw / 2 - 1)};
        if (canPrev) g_regions.push_back({prevR, R_SKIN_PREV});
        if (canNext) g_regions.push_back({nextR, R_SKIN_NEXT});
        auto drawPager = [&](const RECT& rr, const wchar_t* glyph, int id) {
          D2D1_RECT_F rcf{(float)rr.left, (float)rr.top, (float)rr.right, (float)rr.bottom};
          const bool enabledForBg = (id == R_SKIN_PREV) ? canPrev : canNext;
          bool hv = (g_hover == id) && enabledForBg;
          if (hv) {
            // hover 淡入：极浅半透明圆形底（参考图"线条细腻克制 + 极浅圆底"）
            ID2D1SolidColorBrush* hb = nullptr;
            g_rt->CreateSolidColorBrush(D2D1::ColorF(0.10f, 0.12f, 0.16f, 0.08f), &hb);
            if (hb) {
              g_rt->FillEllipse(
                  D2D1::Ellipse(D2D1::Point2F((rr.left + rr.right) / 2.0f,
                                              (rr.top + rr.bottom) / 2.0f),
                                arw / 2, arw / 2),
                  hb);
              hb->Release();
            }
          }
          // 纤细线性箭头：默认中灰、清晰可见但不抢眼；hover 加深
          // 能翻 -> 中灰（hover 更深）；不能翻 -> 更浅的灰（置灰感）
          const bool enabled = (id == R_SKIN_PREV) ? canPrev : canNext;
          D2D1_COLOR_F ac = !enabled ? D2D1::ColorF(0.76f, 0.78f, 0.82f, 1.0f)
                                     : (hv ? D2D1::ColorF(0.10f, 0.13f, 0.18f, 1.0f)
                                           : D2D1::ColorF(0.42f, 0.46f, 0.53f, 1.0f));
          Text(g_rt, glyph, 18.0f, rcf, ac, DWRITE_FONT_WEIGHT_NORMAL,
               DWRITE_TEXT_ALIGNMENT_CENTER);
        };
        drawPager(prevR, L"<", R_SKIN_PREV);
        drawPager(nextR, L">", R_SKIN_NEXT);
      }
    }

    Text(g_rt, L"选中高亮", 17.0f,
         D2D1::RectF(LX + 20, PM + 182, LX + 200, PM + 208), ColF(kText),
         DWRITE_FONT_WEIGHT_SEMI_BOLD);
    {
      const wchar_t* names[4] = {L"浅色底", L"深色底", L"描边",
                                 L"下划线"};
      int selIdx = SelectCurIndex();
      const float bw = (LW - 48 - 14) / 2, bh = 40, g2 = 4;   // 高 40、两行间距 4（行距 44，按用户给定 y）
      for (int i = 0; i < 4; ++i) {
        const int col = i % 2, row = i / 2;
        RECT pr{(int)(LX + 24 + col * (bw + g2)), (int)(PM + 222 + row * (bh + g2)),
                (int)(LX + 24 + col * (bw + g2) + bw), (int)(PM + 223 + row * (bh + g2) + bh)};
        int id = R_SELECT + i;
        g_regions.push_back({pr, id});
        bool on = i == selIdx, hov = g_hover == id;
        D2D1_RECT_F rc2{(float)pr.left, (float)pr.top, (float)pr.right, (float)pr.bottom};
        ID2D1SolidColorBrush* fb = nullptr;
        g_rt->CreateSolidColorBrush(on ? D2D1::ColorF(0.910f, 0.945f, 0.996f, 1.0f)
                                       : (hov ? D2D1::ColorF(0.976f, 0.980f, 0.988f, 1.0f)
                                              : D2D1::ColorF(1, 1, 1, 1)),
                                    &fb);
        if (fb) {
          FillRound(g_rt, rc2, 10, fb);
          fb->Release();
        }
        ID2D1SolidColorBrush* ob = nullptr;
        g_rt->CreateSolidColorBrush(on ? kAcc : D2D1::ColorF(0.902f, 0.914f, 0.937f, 1.0f), &ob);
        if (ob) {
          DrawRound(g_rt, rc2, 10, on ? 1.6f : 1.0f, ob);
          ob->Release();
        }
        Text(g_rt, names[i], 14.0f, rc2, on ? kAcc : ColF(kText), DWRITE_FONT_WEIGHT_NORMAL,
             DWRITE_TEXT_ALIGNMENT_CENTER);
      }
    }

    // ---- 序号样式（原在托盘菜单，现移到这里）----
    Text(g_rt, L"序号样式", 17.0f,
         D2D1::RectF(LX + 20, PM + 331, LX + 220, PM + 357), ColF(kText),
         DWRITE_FONT_WEIGHT_SEMI_BOLD);
    {
      static const wchar_t* kStyles[] = {L"arabic", L"chinese", L"circled", L"roman"};
      static const wchar_t* kLabels[] = {L"1 2 3", L"一 二 三", L"① ② ③", L"Ⅰ Ⅱ Ⅲ"};
      // 当前生效的序号样式：注册表优先，否则用主题里的 numberStyle
      std::wstring curStyle;
      {
        wchar_t ns[32] = {0};
        DWORD ncb = sizeof(ns);
        if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\nysrf", L"NumberStyle", RRF_RT_REG_SZ, nullptr,
                         ns, &ncb) == ERROR_SUCCESS &&
            ns[0])
          curStyle = ns;
        else
          curStyle = UiCurrentTheme().numberStyle;
      }
      const float bw2 = (LW - 48 - 3 * 8) / 4, bh2 = 30, g3 = 8;   // 与「选中高亮」按钮同高（30）
      for (int i = 0; i < 4; ++i) {
        RECT pr{(int)(LX + 24 + i * (bw2 + g3)), (int)(PM + 380),
                (int)(LX + 24 + i * (bw2 + g3) + bw2), (int)(PM + 380 + bh2)};
        const int id = R_NUMSTYLE + i;
        g_regions.push_back({pr, id});
        const bool on = (curStyle == kStyles[i]);
        const bool hov = g_hover == id;
        D2D1_RECT_F rc2{(float)pr.left, (float)pr.top, (float)pr.right, (float)pr.bottom};
        ID2D1SolidColorBrush* fb = nullptr;
        g_rt->CreateSolidColorBrush(on ? D2D1::ColorF(0.910f, 0.945f, 0.996f, 1.0f)
                                       : (hov ? D2D1::ColorF(0.976f, 0.980f, 0.988f, 1.0f)
                                              : D2D1::ColorF(1, 1, 1, 1)),
                                    &fb);
        if (fb) {
          FillRound(g_rt, rc2, 10, fb);
          fb->Release();
        }
        ID2D1SolidColorBrush* ob = nullptr;
        g_rt->CreateSolidColorBrush(on ? kAcc : D2D1::ColorF(0.902f, 0.914f, 0.937f, 1.0f), &ob);
        if (ob) {
          DrawRound(g_rt, rc2, 10, on ? 1.6f : 1.0f, ob);
          ob->Release();
        }
        Text(g_rt, kLabels[i], 13.0f, rc2, on ? kAcc : ColF(kText), DWRITE_FONT_WEIGHT_NORMAL,
             DWRITE_TEXT_ALIGNMENT_CENTER);
      }
    }

  } else if (g_page == 1) {
    // ---- 输入页 ----
    Text(g_rt, L"英文联想", 13.0f, D2D1::RectF(CX, M + 60, CX + 300, M + 90), ColF(kText));
    RECT tr{(int)CX, (int)M + 96, (int)CX + 46, (int)M + 122};
    g_regions.push_back({tr, R_ENSUGGEST});
    DrawToggle(g_rt, D2D1::RectF((float)tr.left, (float)tr.top, (float)tr.right, (float)tr.bottom),
               g_enSuggest, acc);
    Text(g_rt, L"英文模式下候选英文单词", 13.0f,
         D2D1::RectF((float)tr.right + 12, (float)tr.top, (float)tr.right + 300,
                     (float)tr.bottom),
         ColF(kText));
    Text(g_rt, L"关闭后英文模式恢复为一律直通，不再候选英文单词", 12.5f,
         D2D1::RectF(CX, M + 150, CX + 560, M + 178), ColF(kMuted));

    Text(g_rt, L"更新", 14.0f, D2D1::RectF(CX, M + 220, CX + 200, M + 250), ColF(kText),
         DWRITE_FONT_WEIGHT_SEMI_BOLD);
    std::wstring verLine = L"当前版本 " + UpdateLocalVersion();
    Text(g_rt, verLine, 13.0f, D2D1::RectF(CX, M + 258, CX + 420, M + 286), ColF(kText));
    Text(g_rt, UpdateStatusText(), 12.5f, D2D1::RectF(CX, M + 288, CX + 520, M + 314), ColF(kMuted));

    Text(g_rt, L"自动检查更新", 13.0f, D2D1::RectF(CX, M + 330, CX + 240, M + 362), ColF(kText));
    RECT autoRc{(int)CX + 250, (int)M + 334, (int)CX + 296, (int)M + 360};
    g_regions.push_back({autoRc, R_AUTOUPDATE});
    DrawToggle(g_rt, D2D1::RectF((float)autoRc.left, (float)autoRc.top, (float)autoRc.right,
                                 (float)autoRc.bottom),
               UpdateAutoOn(), acc);

    RECT btn{(int)CX, (int)M + 380, (int)CX + 120, (int)M + 414};
    g_regions.push_back({btn, R_CHECKUPDATE});
    ID2D1SolidColorBrush* btnBr = nullptr;
    g_rt->CreateSolidColorBrush(g_hover == R_CHECKUPDATE ? acc : ColF(RGB(236, 240, 245)), &btnBr);
    if (btnBr) {
      FillRound(g_rt, D2D1::RectF((float)btn.left, (float)btn.top, (float)btn.right, (float)btn.bottom),
                8.0f, btnBr);
      btnBr->Release();
    }
    Text(g_rt, L"检查更新", 13.0f,
         D2D1::RectF((float)btn.left, (float)btn.top, (float)btn.right, (float)btn.bottom),
         g_hover == R_CHECKUPDATE ? D2D1::ColorF(1, 1, 1) : ColF(kText), DWRITE_FONT_WEIGHT_NORMAL,
         DWRITE_TEXT_ALIGNMENT_CENTER);
  } else if (g_page == 2) {
    // ---- 属性设置页：输出形态 + 状态栏 + 截图（版式对齐参考图：行式 + 分隔线 +
    //      右侧控件，子行缩进；禁用行置灰） ----
    auto hline = [&](float y) {
      ID2D1SolidColorBrush* lb = nullptr;
      g_rt->CreateSolidColorBrush(ColF(kLine), &lb);
      if (lb) {
        g_rt->FillRectangle(D2D1::RectF((float)CX, y, (float)(CX + CW), y + 1), lb);
        lb->Release();
      }
    };
    const float rowH = 52, subH = 44;

    // 行式分段按钮（右侧对齐，参考图的 简体|繁体 样式：选中段浅强调底+勾+强调字）
    auto drawSegRow = [&](float y, float rh, const wchar_t* label, const wchar_t* const* opts,
                          int nOpts, float segW, int curIdx, bool enabled, int baseId) {
      Text(g_rt, label, 13.5f, D2D1::RectF((float)CX, y, (float)(CX + 240), y + rh),
           ColF(enabled ? kText : kMuted));
      const float segH = 30;
      float sx = CX + CW - segW * nOpts, sy = y + (rh - segH) / 2;
      for (int i = 0; i < nOpts; ++i) {
        D2D1_RECT_F seg = D2D1::RectF(sx + i * segW, sy, sx + (i + 1) * segW, sy + segH);
        int id = baseId + i;
        if (enabled) g_regions.push_back({RECT{(int)seg.left, (int)seg.top, (int)seg.right,
                                               (int)seg.bottom}, id});
        bool on = curIdx == i;
        bool hov = enabled && g_hover == id;
        if (on) {
          ID2D1SolidColorBrush* sb = nullptr;
          g_rt->CreateSolidColorBrush(D2D1::ColorF(acc.r, acc.g, acc.b, enabled ? 0.12f : 0.05f),
                                      &sb);
          if (sb) {
            FillRound(g_rt, seg, 6, sb);
            sb->Release();
          }
        } else if (hov) {
          ID2D1SolidColorBrush* hb = nullptr;
          g_rt->CreateSolidColorBrush(D2D1::ColorF(0.95f, 0.95f, 0.96f, 1), &hb);
          if (hb) {
            FillRound(g_rt, seg, 6, hb);
            hb->Release();
          }
        }
        if (i > 0) {
          ID2D1SolidColorBrush* dv = nullptr;
          g_rt->CreateSolidColorBrush(ColF(kLine), &dv);
          if (dv) {
            g_rt->FillRectangle(D2D1::RectF(seg.left, seg.top + 5, seg.left + 1, seg.bottom - 5),
                                dv);
            dv->Release();
          }
        }
        Text(g_rt, opts[i], 12.5f, seg, on && enabled ? acc : ColF(kMuted),
             on ? DWRITE_FONT_WEIGHT_SEMI_BOLD : DWRITE_FONT_WEIGHT_NORMAL,
             DWRITE_TEXT_ALIGNMENT_CENTER);
        if (on && enabled) { // 选中段左缘的勾（对齐参考图）
          float cx2 = seg.left + 13, cy2 = (seg.top + seg.bottom) / 2;
          ID2D1SolidColorBrush* cb = nullptr;
          g_rt->CreateSolidColorBrush(acc, &cb);
          if (cb) {
            g_rt->DrawLine(D2D1::Point2F(cx2 - 3, cy2), D2D1::Point2F(cx2 - 1, cy2 + 3), cb, 1.8f);
            g_rt->DrawLine(D2D1::Point2F(cx2 - 1, cy2 + 3), D2D1::Point2F(cx2 + 3.5f, cy2 - 2.5f),
                           cb, 1.8f);
            cb->Release();
          }
        }
      }
      ID2D1SolidColorBrush* ob = nullptr;
      g_rt->CreateSolidColorBrush(ColF(kLine), &ob);
      if (ob) {
        DrawRound(g_rt, D2D1::RectF(sx, sy, sx + segW * nOpts, sy + segH), 6, 1.0f, ob);
        ob->Release();
      }
    };

    // 行式开关（右侧对齐）
    auto drawToggleRow = [&](float y, float rh, const wchar_t* label, float labelX, bool on,
                             bool enabled, int id, const wchar_t* note = nullptr) {
      Text(g_rt, label, 13.5f, D2D1::RectF((float)labelX, y, (float)(labelX + 240), y + rh),
           ColF(enabled ? kText : kMuted));
      if (note)
        Text(g_rt, note, 12.0f, D2D1::RectF((float)(labelX + 130), y, (float)(CX + CW - 66), y + rh),
             ColF(kMuted));
      RECT tr{(int)(CX + CW - 46), (int)(y + (rh - 26) / 2), (int)(CX + CW),
              (int)(y + (rh - 26) / 2 + 26)};
      if (enabled) g_regions.push_back({tr, id});
      DrawToggle(g_rt, D2D1::RectF((float)tr.left, (float)tr.top, (float)tr.right, (float)tr.bottom),
                 on && enabled, acc);
    };

    // ---- 输出形态三行（参考图前三行） ----
    float y = M + 62;

    { const wchar_t* opts[2] = {L"简体", L"繁体"};
      drawSegRow(y, rowH, L"简体/繁体", opts, 2, 100, g_traditional ? 1 : 0, true, R_SIMP); }
    hline(y + rowH);
    y = M + 118;
    { const wchar_t* opts[2] = {L"半角", L"全角"};
      drawSegRow(y, rowH, L"半角/全角", opts, 2, 100, g_fullWidth ? 1 : 0, true, R_HALF); }
    hline(y + rowH);
    y = M + 174;
    { const wchar_t* opts[2] = {L"中文", L"英文"};
      drawSegRow(y, rowH, L"中文/英文", opts, 2, 100, g_defaultEn ? 1 : 0, true, R_CN); }
    hline(y + rowH);

    // ---- 状态栏一行 + 三个缩进子行（参考图：隐藏状态栏组） ----
    y = M + 230;
    drawToggleRow(y, rowH, L"隐藏状态栏", CX, g_stHide, true, R_STHIDE);
    hline(y + rowH);
    y = M + 286;
    drawToggleRow(y, subH, L"显示输入法指示器", CX + 26, g_stInd, true, R_STIND);
    y = M + 334;
    drawToggleRow(y, subH, L"状态栏嵌入语言栏", CX + 26, g_stDock, true, R_STDOCK,
                  L"常驻任务栏区，不随激活起落");
    y = M + 382;
    drawToggleRow(y, subH, L"全屏隐藏状态栏", CX + 26, g_stFs, !g_stHide, R_STFS);
    hline(y + subH);

    // ---- 截图组（小节标题 + 三行 + 用法提示） ----
    Text(g_rt, L"截图", 14.0f, D2D1::RectF((float)CX, M + 442, (float)(CX + 200), M + 442 + 30),
         ColF(kText), DWRITE_FONT_WEIGHT_SEMI_BOLD);
    const COLORREF shotTxt = g_shotOn ? kText : kMuted;
    y = M + 476;
    drawToggleRow(y, rowH, L"启用截图", CX, g_shotOn, true, R_SHOT_ENABLE);
    hline(y + rowH);
    // 只有启用截图时，才展示（也才能设置）快捷键与自动保存
    if (g_shotOn) {
      y = M + 532;
      { const wchar_t* opts[3] = {CaptureHotkeyLabel(0), CaptureHotkeyLabel(1),
                                  CaptureHotkeyLabel(2)};
        drawSegRow(y, rowH, L"快捷键【双击全屏，Esc 或右键取消】", opts, 3, 132, g_shotKeyIdx, true, R_SHOT_KEY); }
      hline(y + rowH);
      y = M + 588;
      drawToggleRow(y, rowH, L"自动保存", CX + 26, g_shotSave, true, R_SHOT_SAVE,
                    L"复制到剪贴板的同时保存 PNG 到「图片\\nysrf截图」");
    }


    // 双拼输入（放在本页最下面）：随截图开关自适应 —— 截图关时上移，开时下移
    const float spY = g_shotOn ? (M + 646) : (M + 544);   // 截图开时紧跟自动保存（原 +700 间距过大）
    hline(spY - 6);
    drawToggleRow(spY, rowH, L"双拼输入", CX, g_shuangpin, true, R_SHUANGPIN);
  } else {
    // ---- 符号面板（独立模块：按分类分区展示，点一下复制到剪贴板）----
    struct SymCat {
      const wchar_t* name;
      const wchar_t* syms[10];
      int count;
    };
    static const SymCat kCats[] = {
        {L"标点符号",
         {L"。", L"，", L"、", L"；", L"：", L"？", L"！", L"…", L"——", L"·"}, 10},
        {L"括号引号",
         {L"《", L"》", L"（", L"）", L"【", L"】", L"“", L"”", L"‘", L"’"}, 10},
        {L"单位符号",
         {L"～", L"—", L"–", L"‰", L"℃", L"°", L"±", L"×", L"÷", L"§"}, 10},
        {L"箭头形状",
         {L"→", L"←", L"↑", L"↓", L"↔", L"⇒", L"⇔", L"★", L"☆", L"♥"}, 10},
        {L"数学符号",
         {L"♡", L"√", L"∞", L"≈", L"≠", L"≤", L"≥", L"∫", L"∑", L"π"}, 10},
        {L"特殊字符",
         {L"Ω", L"¶", L"©", L"®", L"™", L"¥", L"€", L"£", L"¢", L"¤"}, 10},
        {L"带圈数字",
         {L"①", L"②", L"③", L"④", L"⑤", L"⑥", L"⑦", L"⑧", L"⑨", L"⑩"}, 10},
        {L"罗马数字",
         {L"Ⅰ", L"Ⅱ", L"Ⅲ", L"Ⅳ", L"Ⅴ", L"Ⅵ", L"Ⅶ", L"Ⅷ", L"Ⅸ", L"Ⅹ"}, 10},
    };
    const int kCatCount = (int)(sizeof(kCats) / sizeof(kCats[0]));
    const int kPerRow = 10;
    const float cellW = 66, cellH = 40, catGap = 14;
    float sy = M + 54;
    int symIndex = 0;
    for (int c = 0; c < kCatCount; ++c) {
      // 分类标题：左侧强调色小竖条 + 分类名
      {
        ID2D1SolidColorBrush* bb = nullptr;
        g_rt->CreateSolidColorBrush(D2D1::ColorF(acc.r, acc.g, acc.b, 0.85f), &bb);
        if (bb) {
          FillRound(g_rt, D2D1::RectF((float)CX, sy + 5, (float)CX + 3, sy + 19), 1.5f, bb);
          bb->Release();
        }
        Text(g_rt, kCats[c].name, 12.5f,
             D2D1::RectF((float)CX + 10, sy, (float)(CX + 200), sy + 24), ColF(kMuted),
             DWRITE_FONT_WEIGHT_SEMI_BOLD);
      }
      sy += 24;
      // 符号格
      for (int k = 0; k < kCats[c].count; ++k) {
        const int col = k % kPerRow;
        const float x = (float)CX + col * cellW;
        RECT sr{(int)x, (int)sy, (int)(x + cellW - 6), (int)(sy + cellH)};
        g_regions.push_back({sr, R_SYM_BASE + symIndex});
        const bool hov = (g_hover == R_SYM_BASE + symIndex);
        D2D1_RECT_F rc = D2D1::RectF((float)sr.left, (float)sr.top, (float)sr.right,
                                     (float)sr.bottom);
        {
          ID2D1SolidColorBrush* bg = nullptr;
          if (hov) {
            g_rt->CreateSolidColorBrush(D2D1::ColorF(acc.r, acc.g, acc.b, 0.12f), &bg);
          } else {
            g_rt->CreateSolidColorBrush(D2D1::ColorF(1.0f, 1.0f, 1.0f, 1.0f), &bg);
          }
          if (bg) {
            FillRound(g_rt, rc, 7, bg);
            bg->Release();
          }
        }
        {
          ID2D1SolidColorBrush* ob = nullptr;
          g_rt->CreateSolidColorBrush(hov ? D2D1::ColorF(acc.r, acc.g, acc.b, 0.55f)
                                          : ColF(kLine), &ob);
          if (ob) {
            DrawRound(g_rt, rc, 7, 1.0f, ob);
            ob->Release();
          }
        }
        Text(g_rt, kCats[c].syms[k], 15.5f, rc, ColF(kText),
             DWRITE_FONT_WEIGHT_NORMAL, DWRITE_TEXT_ALIGNMENT_CENTER);
        ++symIndex;
      }
      sy += cellH + catGap;
    }
  }

  g_rt->EndDraw();
  Present();
}

// SEH 包装：渲染崩溃不能带崩整个输入法进程
DWORD RenderSEH() {
  __try {
    Render();
    return 0;
  } __except (EXCEPTION_EXECUTE_HANDLER) {
    return GetExceptionCode();
  }
}

// ---- 交互 ----

// 符号拖放：按下时记住格子，移动超过阈值就开始 DoDragDrop
static int g_symDragId = 0;
static POINT g_symDragFrom{0, 0};

void OnClick(int id) {
  // 符号面板：点格子即复制到剪贴板
  if (id >= R_SYM_BASE && id < R_SYM_BASE + 80) {
    static const wchar_t* kSymCopy[] = {
        L"。", L"，", L"、", L"；", L"：", L"？", L"！", L"…", L"——", L"·",
        L"《", L"》", L"（", L"）", L"【", L"】", L"“", L"”", L"‘", L"’",
        L"～", L"—", L"–", L"‰", L"℃", L"°", L"±", L"×", L"÷", L"§",
        L"→", L"←", L"↑", L"↓", L"↔", L"⇒", L"⇔", L"★", L"☆", L"♥",
        L"♡", L"√", L"∞", L"≈", L"≠", L"≤", L"≥", L"∫", L"∑", L"π",
        L"Ω", L"¶", L"©", L"®", L"™", L"¥", L"€", L"£", L"¢", L"¤",
        L"①", L"②", L"③", L"④", L"⑤", L"⑥", L"⑦", L"⑧", L"⑨", L"⑩",
        L"Ⅰ", L"Ⅱ", L"Ⅲ", L"Ⅳ", L"Ⅴ", L"Ⅵ", L"Ⅶ", L"Ⅷ", L"Ⅸ", L"Ⅹ",
    };
    const int k = id - R_SYM_BASE;
    if (k >= 0 && k < (int)(sizeof(kSymCopy) / sizeof(kSymCopy[0]))) {
      // 单击：复制到剪贴板
      if (OpenClipboard(g_wnd)) {
        EmptyClipboard();
        const size_t sz = (wcslen(kSymCopy[k]) + 1) * sizeof(wchar_t);
        HGLOBAL hg = GlobalAlloc(GMEM_MOVEABLE, sz);
        if (hg) {
          void* dst = GlobalLock(hg);
          if (dst) {
            memcpy(dst, kSymCopy[k], sz);
            GlobalUnlock(hg);
            SetClipboardData(CF_UNICODETEXT, hg);
          }
        }
        CloseClipboard();
      }
    }
    return;
  }  if (id >= R_THEME && id < R_THEME + 15) {
    int i = g_skinPage * 15 + (id - R_THEME); // 卡片下标是页内偏移，映射到全局
    if (i >= 0 && i < (int)g_cards.size() && g_cards[i].file != g_themeName) {
      ApplyThemeByName(g_cards[i].file);
      g_themeName = g_cards[i].file;
      DWORD e = RenderSEH(); // 整窗换色（强调色随新主题）
      if (e) SLog("render crash in theme pick");
    }
    return;
  }
  switch (id) {
    case R_NAV_APP:
    case R_NAV_INPUT:
    case R_NAV_PROP:
    case R_NAV_SYMBOLS: {
      // 左侧导航切换页面（渲染只注册了命中区，这里必须有处理——曾整体漏掉，
      // 表现为"点击导航没反应"）
      g_page = (id == R_NAV_INPUT) ? 1 : (id == R_NAV_PROP ? 2 : (id == R_NAV_SYMBOLS ? 3 : 0));
      DWORD e = RenderSEH();
      if (e) SLog("render crash in nav");
      return;
    }
    case R_SKIN_PREV:
    case R_SKIN_NEXT: {
      int pages = ((int)g_cards.size() + 14) / 15;
      if (pages < 1) pages = 1;
      if (id == R_SKIN_PREV) {
        if (g_skinPage > 0) g_skinPage--;
      } else {
        if (g_skinPage + 1 < pages) g_skinPage++;
      }
      DWORD e = RenderSEH();
      if (e) SLog("render crash in skin page");
      return;
    }
    case R_LAYOUT_H:
    case R_LAYOUT_V: {
      bool vertical = id == R_LAYOUT_V;
      UiSetVertical(vertical);
      RegSetStr(L"layout", vertical ? L"v" : L"h");
      g_engineShared.horizontal = !vertical;
      DWORD e = RenderSEH();
      if (e) SLog("render crash in layout");
      return;
    }
    // 选中高亮（四个按钮共用：浅色底/深色底/描边/下划线）
    case R_SELECT:
    case R_SELECT + 1:
    case R_SELECT + 2:
    case R_SELECT + 3: {
      int i = id - R_SELECT;
      g_selectStyle = kSelectStyles[i];
      RegSetStr(L"SelectStyle", kSelectStyles[i]);
      UiSetSelectStyle(g_selectStyle);
      DWORD e = RenderSEH();
      if (e) SLog("render crash in select");
      return;
    }
    // 序号样式（四个按钮：阿拉伯/中文/带圈/罗马）
    case R_NUMSTYLE:
    case R_NUMSTYLE + 1:
    case R_NUMSTYLE + 2:
    case R_NUMSTYLE + 3: {
      static const wchar_t* kNumStyleVals[] = {L"arabic", L"chinese", L"circled", L"roman"};
      const std::wstring st = kNumStyleVals[id - R_NUMSTYLE];
      RegSetStr(L"NumberStyle", st.c_str());
      UiSetNumberStyle(st);
      // 关键修复：设置窗**没有 WM_PAINT 分支**，InvalidateRect 只是标记、并不会触发 Render，
      // 于是序号样式的选中态要等到下一次鼠标移动（hover 变化 -> RenderSEH）才更新，
      // 表现为点击后 0.6~2 秒才生效。这里和其余按钮保持一致，直接同步重绘。
      DWORD e = RenderSEH();
      if (e) SLog("render crash in numstyle");
      return;
    }
    case R_SHUANGPIN: {
      g_shuangpin = !g_shuangpin;
      RegSetDword(L"Shuangpin", g_shuangpin ? 1 : 0);
      g_engineShared.shuangpin = g_shuangpin;
      DWORD e = RenderSEH();
      if (e) SLog("render crash in shuangpin");
      return;
    }
    case R_ENSUGGEST: {
      g_enSuggest = !g_enSuggest;
      RegSetDword(L"EnSuggest", g_enSuggest ? 1 : 0);
      g_engineShared.enSuggest = g_enSuggest;
      DWORD e = RenderSEH();
      if (e) SLog("render crash in ensuggest");
      return;
    }
    case R_AUTOUPDATE: {
      UpdateSetAuto(!UpdateAutoOn());
      DWORD e = RenderSEH();
      if (e) SLog("render crash in autoupdate");
      return;
    }
    case R_CHECKUPDATE: {
      UpdateCheckNow(true);
      DWORD e = RenderSEH();
      if (e) SLog("render crash in checkupdate");
      return;
    }
    case R_SHOT_ENABLE: {
      g_shotOn = !g_shotOn;
      RegSetDword(L"Screenshot", g_shotOn ? 1 : 0);
      CaptureReload(); // 立即挂/摘全局快捷键
      DWORD e = RenderSEH();
      if (e) SLog("render crash in shot enable");
      return;
    }
    case R_SIMP:
    case R_TRAD: {
      g_traditional = id == R_TRAD;
      NysrfSetTraditional(g_traditional); // 注册表 + 引擎出口标志，下一键生效
      DWORD e = RenderSEH();
      if (e) SLog("render crash in trad");
      return;
    }
    case R_HALF:
    case R_FULLW: {
      g_fullWidth = id == R_FULLW;
      NysrfSetFullWidth(g_fullWidth); // 内部会回调 UiSetFullWidthUi 刷新状态栏字样
      DWORD e = RenderSEH();
      if (e) SLog("render crash in fullwidth");
      return;
    }
    case R_CN:
    case R_EN: {
      g_defaultEn = id == R_EN;
      NysrfSetEnglishDefault(g_defaultEn); // 写默认值并同步活动会话
      DWORD e = RenderSEH();
      if (e) SLog("render crash in en default");
      return;
    }
    case R_STHIDE: {
      g_stHide = !g_stHide;
      RegSetDword(L"StatusHidden", g_stHide ? 1 : 0);
      UiSetStatusPrefs(g_stHide, g_stDock, g_stFs);
      DWORD e = RenderSEH();
      if (e) SLog("render crash in st hide");
      return;
    }
    case R_STIND: {
      g_stInd = !g_stInd;
      RegSetDword(L"ImeIndicator", g_stInd ? 1 : 0);
      UiSetImeIndicator(g_stInd);
      DWORD e = RenderSEH();
      if (e) SLog("render crash in st ind");
      return;
    }
    case R_STDOCK: {
      g_stDock = !g_stDock;
      RegSetDword(L"StatusDocked", g_stDock ? 1 : 0);
      UiSetStatusPrefs(g_stHide, g_stDock, g_stFs);
      DWORD e = RenderSEH();
      if (e) SLog("render crash in st dock");
      return;
    }
    case R_STFS: {
      if (g_stHide) return; // 隐藏状态下该行禁用（渲染不登记区域，双保险）
      g_stFs = !g_stFs;
      RegSetDword(L"HideFullscreen", g_stFs ? 1 : 0);
      UiSetStatusPrefs(g_stHide, g_stDock, g_stFs);
      DWORD e = RenderSEH();
      if (e) SLog("render crash in st fs");
      return;
    }
    case R_SHOT_KEY:
    case R_SHOT_KEY + 1:
    case R_SHOT_KEY + 2: {
      g_shotKeyIdx = id - R_SHOT_KEY;
      RegSetDword(L"ShotHotkey", (DWORD)g_shotKeyIdx);
      CaptureReload();
      DWORD e = RenderSEH();
      if (e) SLog("render crash in shot key");
      return;
    }
    case R_SHOT_SAVE: {
      g_shotSave = !g_shotSave;
      RegSetDword(L"ShotSave", g_shotSave ? 1 : 0);
      DWORD e = RenderSEH();
      if (e) SLog("render crash in shot save");
      return;
    }
    case R_CLOSE:
      DestroyWindow(g_wnd);
      return;
  }
}

int HitTest(int x, int y) {
  for (auto& r : g_regions)
    if (x >= r.rc.left && x < r.rc.right && y >= r.rc.top && y < r.rc.bottom) return r.id;
  return -1;
}

LRESULT CALLBACK WndProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
  switch (msg) {
    case WM_MOUSEMOVE: {
      // 从符号格拖出去：移动超过 4px 就启动系统拖放
      if (g_symDragId && (wp & MK_LBUTTON)) {
        const int dx = GET_X_LPARAM(lp) - g_symDragFrom.x;
        const int dy = GET_Y_LPARAM(lp) - g_symDragFrom.y;
        if (dx * dx + dy * dy > 16) {
          const int dragId = g_symDragId;
          g_symDragId = 0;
          ReleaseCapture();
          // 先把符号写进剪贴板（单击逻辑相同），DOdragdrop 直接取它
          OnClick(dragId);
          OleInitialize(nullptr);   // 已初始化会返回 S_FALSE，无妨
          NysrfStartSymbolDrag(h);
          OleUninitialize();
          return 0;
        }
      }
      int id = HitTest(GET_X_LPARAM(lp), GET_Y_LPARAM(lp));
      if (id != g_hover) {
        g_hover = id;
        DWORD e = RenderSEH();
        if (e) SLog("render crash in hover");
      }
      return 0;
    }
    case WM_LBUTTONDOWN: {
      // 任何点击都重绘一次：选皮肤/改布局/改高亮后，英雄卡预览要立刻跟着变
      InvalidateRect(h, nullptr, FALSE);
      const int id = HitTest(GET_X_LPARAM(lp), GET_Y_LPARAM(lp));
      if (id >= R_SYM_BASE && id < R_SYM_BASE + 80) {
        g_symDragId = id;
        g_symDragFrom.x = GET_X_LPARAM(lp);
        g_symDragFrom.y = GET_Y_LPARAM(lp);
        SetCapture(h);
      }
      return 0; // 按下不动作，抬起命中
    }
    case WM_LBUTTONUP: {
      if (g_symDragId) { g_symDragId = 0; ReleaseCapture(); }
      int id = HitTest(GET_X_LPARAM(lp), GET_Y_LPARAM(lp));
      if (id > 0) OnClick(id);
      return 0;
    }
    case WM_KEYDOWN:
      if (wp == VK_ESCAPE) DestroyWindow(h);
      return 0;
    case WM_NCHITTEST: {
      // 标题栏区域拖拽；命中控件时让控件自己处理
      POINT pt{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
      ScreenToClient(h, &pt);
      if (pt.y < 44 && HitTest(pt.x, pt.y) < 0) return HTCAPTION;
      return HTCLIENT;
    }
    case WM_CLOSE:
      DestroyWindow(h);
      return 0;
    case WM_DESTROY:
      if (g_wnd == h) g_wnd = nullptr;
      return 0;
  }
  return DefWindowProcW(h, msg, wp, lp);
}

bool EnsureD2D() {
  static bool init = false;
  if (init) return true;
  CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED); // WIC 需要 COM
  if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, &g_d2f))) return false;
  if (FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                                 (IUnknown**)&g_dwf)))
    return false;
  auto props = D2D1::RenderTargetProperties(
      D2D1_RENDER_TARGET_TYPE_DEFAULT,
      D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));
  if (FAILED(g_d2f->CreateDCRenderTarget(&props, &g_rt))) return false;
  g_rt->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
  init = true;
  return true;
}

} // namespace

void SettingsRefresh() {
  if (!g_wnd) return;
  DWORD e = RenderSEH();
  if (e) SLog("render crash in update refresh");
}

void OpenSettingsDialog() {
  if (g_wnd) {
    ShowWindow(g_wnd, SW_RESTORE);
    SetForegroundWindow(g_wnd);
    return;
  }
  if (!EnsureD2D()) return;
  // 每次打开设置窗都重新读当前主题并重扫列表。
  // 设置窗是独立进程：用户在主引擎里换过皮肤后，这里的 g_themeName 还是旧的，
  // 会让「当前：xxx」「卡片勾选」「英雄卡预览」三处对不上。
  {
    wchar_t tn[64] = {0};
    DWORD ncb = sizeof(tn);
    if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\nysrf", L"theme", RRF_RT_REG_SZ, nullptr, tn,
                     &ncb) == ERROR_SUCCESS &&
        tn[0])
      g_themeName = tn;
  }
  LoadCards();
  g_enSuggest = RegGetDword(L"EnSuggest", 0) != 0;
  g_shuangpin = RegGetDword(L"Shuangpin", 0) != 0;
  g_engineShared.shuangpin = g_shuangpin;
  g_shotOn = RegGetDword(L"Screenshot", 1) != 0;
  g_shotKeyIdx = (int)RegGetDword(L"ShotHotkey", 0);
  if (g_shotKeyIdx < 0 || g_shotKeyIdx >= CaptureHotkeyCount()) g_shotKeyIdx = 0;
  g_shotSave = RegGetDword(L"ShotSave", 1) != 0;
  // 输出形态：中英/半全角优先问引擎侧真值（可能有活动会话），其余读注册表
  g_traditional = RegGetDword(L"Traditional", 0) != 0;
  g_fullWidth = NysrfQueryFullWidth();
  g_defaultEn = NysrfQueryEnglish();
  g_stHide = RegGetDword(L"StatusHidden", 1) != 0;
  g_stInd = RegGetDword(L"ImeIndicator", 0) != 0;
  g_stDock = RegGetDword(L"StatusDocked", 0) != 0;
  g_stFs = RegGetDword(L"HideFullscreen", 0) != 0;

  WNDCLASSEXW wc{};
  wc.cbSize = sizeof(wc);
  wc.lpfnWndProc = WndProc;
  wc.hInstance = GetModuleHandleW(nullptr);
  wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
  wc.lpszClassName = kClass;
  RegisterClassExW(&wc);

  g_winW = 1180;
  g_winH = 730;   // 加高：英雄卡 156 + 左右双卡 + 皮肤 3 行网格，690 放不下第三行 // 新版外壳：顶部 Tab 栏 + 双列卡片（外观页左「显示设置/选中高亮」右「选择皮肤」）
  g_wnd = CreateWindowExW(WS_EX_LAYERED | WS_EX_APPWINDOW, kClass, L"", WS_POPUP, CW_USEDEFAULT,
                          CW_USEDEFAULT, g_winW, g_winH, nullptr, nullptr, GetModuleHandleW(nullptr),
                          nullptr);
  if (!g_wnd) return;
  // 居中于主屏工作区
  RECT wa;
  SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
  SetWindowPos(g_wnd, nullptr, (wa.right - wa.left - g_winW) / 2 + wa.left,
               (wa.bottom - wa.top - g_winH) / 2 + wa.top, g_winW, g_winH, SWP_NOZORDER);

  // 进程是 DPI 虚拟化的（150% 显示器上创建 1180 宽窗口，物理客户区只有 786）。
  // 按实测客户区反推放大窗口，让物理像素 ≈ g_winW x g_winH，布局坐标才能与像素 1:1，
  // 否则整套 UI 会被压扁到 2/3、留白与字号全部失真。
  {
    RECT cr{0, 0, 0, 0};
    if (GetClientRect(g_wnd, &cr) && cr.right > 100 && cr.bottom > 100) {
      const double k = (double)g_winW / (double)cr.right;
      if (k > 1.05) {
        RECT wr{0, 0, 0, 0};
        GetWindowRect(g_wnd, &wr);
        const int nw = (int)((wr.right - wr.left) * k);
        const int nh = (int)((wr.bottom - wr.top) * k);
        SetWindowPos(g_wnd, nullptr, wr.left, wr.top, nw, nh, SWP_NOZORDER | SWP_NOMOVE);
      }
    }
  }

  ShowWindow(g_wnd, SW_SHOW);
  SetForegroundWindow(g_wnd);
  DWORD e = RenderSEH();
  if (e) {
    char b[96];
    StringCchPrintfA(b, ARRAYSIZE(b), "render crash on open code=%u", e);
    SLog(b);
  }
}
