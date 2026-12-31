#pragma once
#include <windows.h>
#include <string>

// .theme 文件：INI 风格。bg 支持 gradient(#a,#b,角度) / solid(#x) / #RRGGBB / #AARRGGBB
struct Theme {
  std::wstring name;
  bool bgGrad = true;
  int bgAngle = 180;
  COLORREF bg1 = RGB(245, 252, 248);
  COLORREF bg2 = RGB(233, 246, 239);
  DWORD bg1Argb = 0xFFF5FCF8; // 支持带 alpha 的底色（毛玻璃 M4 用）
  DWORD bg2Argb = 0xFFE9F6EF;
  COLORREF border = RGB(200, 231, 214);
  int radius = 12;
  int padX = 10;
  int padY = 8;
  bool shadow = true;
  std::wstring compFont = L"Microsoft YaHei";
  float compSize = 15;
  COLORREF compColor = RGB(18, 128, 91);
  COLORREF compHi = RGB(14, 159, 110);
  std::wstring candFont = L"Microsoft YaHei";
  float candSize = 14;
  float firstSize = 16;
  COLORREF candColor = RGB(36, 65, 58);
  COLORREF firstColor = RGB(14, 159, 110);
  COLORREF numberColor = RGB(138, 168, 155);
  // 候选序号样式：arabic(1，默认) / chinese(二) / circled(②) / roman(Ⅱ)
  // 实现在 server/numfmt.h；候选窗、演示与设置窗预览共用同一套格式化，所以改这里就都变
  std::wstring numberStyle = L"arabic";
  DWORD dividerArgb = 0x2824413A;
  DWORD selectArgb = 0; // 选中候选背景（ARGB）；0 = 由 firstColor 按 selectStyle 推导
  // 选中高亮样式：tint(淡色底) / solid(实色底+反白字) / outline(描边) / underline(下划线)
  std::wstring selectStyle = L"tint";
  COLORREF selectText = RGB(255, 255, 255); // solid 样式下选中项的文字/序号色
  bool firstGrad = false;
  COLORREF firstGrad1 = RGB(167, 139, 250);
  COLORREF firstGrad2 = RGB(244, 114, 182);
  // 候选窗背景贴图（PNG/JPG）：拉伸铺满整个候选窗，圆角裁剪；相对路径相对 .theme 所在目录
  std::wstring bgImage;
  // 主体（插画人物）的归一化包围框 x,y,w,h（相对 bgImage，0..1）。竖排窄窗用它取景：
  // 在"完整包含该框"的前提下尽量放大，保证人物不被裁掉。留空则退化为右侧区域估计。
  float subjX = 0, subjY = 0, subjW = 0, subjH = 0;
  bool hasSubj = false;

  bool Load(const std::wstring& path);
};

// 解析 #RRGGBB -> COLORREF；#AARRGGBB -> COLORREF（低24位），alpha 返回到 argb
DWORD ParseArgb(const std::wstring& s, bool* ok = nullptr);
