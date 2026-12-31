#include "server/theme.h"
#include <string>
#include <vector>

static std::wstring Trim(const std::wstring& s) {
  size_t a = s.find_first_not_of(L" \t\r\n");
  if (a == std::wstring::npos) return L"";
  size_t b = s.find_last_not_of(L" \t\r\n");
  return s.substr(a, b - a + 1);
}

DWORD ParseArgb(const std::wstring& s0, bool* ok) {
  if (ok) *ok = false;
  std::wstring s = Trim(s0);
  if (s.empty() || s[0] != L'#') return 0;
  s = s.substr(1);
  if (s.size() != 6 && s.size() != 8) return 0;
  DWORD val = 0;
  for (wchar_t c : s) {
    int d;
    if (c >= L'0' && c <= L'9') d = c - L'0';
    else if (c >= L'a' && c <= L'f') d = c - L'a' + 10;
    else if (c >= L'A' && c <= L'F') d = c - L'A' + 10;
    else return 0;
    val = (val << 4) | d;
  }
  if (ok) *ok = true;
  return s.size() == 8 ? val : (0xFF000000 | val);
}

static COLORREF Col(const std::wstring& s, COLORREF def) {
  bool ok;
  DWORD argb = ParseArgb(s, &ok);
  return ok ? (argb & 0xFFFFFF) : def;
}

// gradient(#a,#b,角度) / solid(#x) / #RRGGBB / #AARRGGBB
static bool ParseBg(const std::wstring& v, Theme* t) {
  std::wstring s = Trim(v);
  if (s.rfind(L"gradient(", 0) == 0) {
    size_t close = s.rfind(L')');
    if (close == std::wstring::npos) return false;
    std::wstring body = s.substr(9, close - 9);
    size_t c1 = body.find(L'#');
    size_t comma = body.find(L',', c1);
    size_t c2 = body.find(L'#', comma);
    size_t comma2 = body.find(L',', c2);
    if (c1 == std::wstring::npos || comma == std::wstring::npos || c2 == std::wstring::npos)
      return false;
    bool ok1, ok2;
    DWORD a1 = ParseArgb(Trim(body.substr(c1, comma - c1)), &ok1);
    DWORD a2 = ParseArgb(Trim(body.substr(c2, comma2 == std::wstring::npos
                                                ? std::wstring::npos
                                                : comma2 - c2)),
                         &ok2);
    if (!ok1 || !ok2) return false;
    t->bgGrad = true;
    t->bg1Argb = a1;
    t->bg2Argb = a2;
    t->bg1 = a1 & 0xFFFFFF;
    t->bg2 = a2 & 0xFFFFFF;
    if (comma2 != std::wstring::npos)
      t->bgAngle = _wtoi(Trim(body.substr(comma2 + 1)).c_str());
    return true;
  }
  std::wstring body = s;
  if (s.rfind(L"solid(", 0) == 0) {
    size_t close = s.rfind(L')');
    body = close == std::wstring::npos ? s.substr(6) : s.substr(6, close - 6);
  }
  bool ok;
  DWORD a = ParseArgb(body, &ok);
  if (!ok) return false;
  t->bgGrad = false;
  t->bg1Argb = t->bg2Argb = a;
  t->bg1 = t->bg2 = a & 0xFFFFFF;
  return true;
}

bool Theme::Load(const std::wstring& path) {
  // 主题含中文，统一按 UTF-8 读取
  HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                         FILE_ATTRIBUTE_NORMAL, nullptr);
  if (h == INVALID_HANDLE_VALUE) return false;
  DWORD size = GetFileSize(h, nullptr);
  std::vector<char> raw(size + 1, 0);
  DWORD got = 0;
  ReadFile(h, raw.data(), size, &got, nullptr);
  CloseHandle(h);
  // bgImage 的相对路径基准 = .theme 文件所在目录
  std::wstring themeDir = path;
  size_t dirSlash = themeDir.find_last_of(L'\\');
  themeDir = dirSlash == std::wstring::npos ? L"." : themeDir.substr(0, dirSlash);
  // 跳过 UTF-8 BOM
  const char* p = raw.data();
  if (got >= 3 && (unsigned char)p[0] == 0xEF && (unsigned char)p[1] == 0xBB &&
      (unsigned char)p[2] == 0xBF) {
    p += 3;
    got -= 3;
  }
  int wlen = MultiByteToWideChar(CP_UTF8, 0, p, got, nullptr, 0);
  std::wstring text(wlen, 0);
  MultiByteToWideChar(CP_UTF8, 0, p, got, &text[0], wlen);

  std::wstring section;
  size_t pos = 0;
  while (pos <= text.size()) {
    size_t eol = text.find(L'\n', pos);
    std::wstring line = text.substr(pos, eol == std::wstring::npos ? std::wstring::npos : eol - pos);
    if (eol == std::wstring::npos) break;
    pos = eol + 1;
    size_t semi = line.find(L';');
    if (semi != std::wstring::npos) line = line.substr(0, semi);
    line = Trim(line);
    if (line.empty()) continue;
    if (line[0] == L'[' && line.back() == L']') {
      section = line.substr(1, line.size() - 2);
      continue;
    }
    size_t eq = line.find(L'=');
    if (eq == std::wstring::npos) continue;
    std::wstring key = Trim(line.substr(0, eq));
    std::wstring val = Trim(line.substr(eq + 1));
    if (section == L"meta") {
      if (key == L"name") name = val;
    } else if (section == L"window") {
      if (key == L"bg")
        ParseBg(val, this);
      else if (key == L"border")
        border = Col(val, border);
      else if (key == L"radius")
        radius = _wtoi(val.c_str());
      else if (key == L"padX")
        padX = _wtoi(val.c_str());
      else if (key == L"padY")
        padY = _wtoi(val.c_str());
      else if (key == L"shadow")
        shadow = val != L"0";
      else if (key == L"bgImage") {
        // 候选窗背景贴图：相对路径相对 .theme 所在目录
        if (val.size() > 2 && val[1] == L':')
          bgImage = val;
        else
          bgImage = themeDir + L"\\" + val;
      } else if (key == L"subjBox") {
        // 主体包围框：x,y,w,h 四个 0..1 的数（逗号分隔），由 tools/install_skins.py 生成
        float v[4] = {0, 0, 0, 0};
        int n = swscanf_s(val.c_str(), L"%f,%f,%f,%f", &v[0], &v[1], &v[2], &v[3]);
        if (n == 4 && v[2] > 0.02f && v[3] > 0.05f) {
          subjX = v[0];
          subjY = v[1];
          subjW = v[2];
          subjH = v[3];
          hasSubj = true;
        }
      }
    } else if (section == L"composition") {
      if (key == L"font")
        compFont = val;
      else if (key == L"size")
        compSize = (float)_wtof(val.c_str());
      else if (key == L"color")
        compColor = Col(val, compColor);
      else if (key == L"highlight")
        compHi = Col(val, compHi);
    } else if (section == L"candidate") {
      if (key == L"font")
        candFont = val;
      else if (key == L"size")
        candSize = (float)_wtof(val.c_str());
      else if (key == L"firstSize")
        firstSize = (float)_wtof(val.c_str());
      else if (key == L"color")
        candColor = Col(val, candColor);
      else if (key == L"firstColor")
        firstColor = Col(val, firstColor);
      else if (key == L"numberColor")
        numberColor = Col(val, numberColor);
      else if (key == L"numberStyle") {
        // 候选序号样式；不写默认 arabic。做个小写化后比对，避免大小写写错就不生效
        std::wstring v2 = val;
        for (auto& ch : v2)
          if (ch >= L'A' && ch <= L'Z') ch = (wchar_t)(ch + 32);
        if (v2 == L"chinese" || v2 == L"han" || v2 == L"circled" || v2 == L"circle" ||
            v2 == L"roman" || v2 == L"arabic" || v2 == L"digit")
          numberStyle = v2;
      }
      else if (key == L"divider") {
        bool ok;
        DWORD a = ParseArgb(val, &ok);
        if (ok) dividerArgb = a;
      } else if (key == L"selectBg") {
        // 选中候选的高亮色（#AARRGGBB）；不写就由 firstColor 按 selectStyle 推导
        bool ok;
        DWORD a = ParseArgb(val, &ok);
        if (ok) selectArgb = a;
      } else if (key == L"selectStyle") {
        selectStyle = val; // tint / solid / outline / underline
      } else if (key == L"selectText") {
        selectText = Col(val, selectText);
      } else if (key == L"firstGradient") {
        if (val == L"none") {
          firstGrad = false;
        } else {
          size_t c1 = val.find(L'#');
          size_t comma = val.find(L',', c1);
          size_t c2 = val.find(L'#', comma);
          if (c1 != std::wstring::npos && comma != std::wstring::npos && c2 != std::wstring::npos) {
            firstGrad1 = Col(Trim(val.substr(c1, comma - c1)), firstGrad1);
            firstGrad2 = Col(Trim(val.substr(c2)), firstGrad2);
            firstGrad = true;
          }
        }
      }
    }
  }
  return !name.empty();
}
