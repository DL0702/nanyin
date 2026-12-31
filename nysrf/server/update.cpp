#include "server/update.h"

#include <shellapi.h>
#include <winhttp.h>
#include <string>
#include <vector>

#pragma comment(lib, "winhttp.lib")

namespace {

HWND g_main = nullptr;
HANDLE g_thread = nullptr;
volatile LONG g_busy = 0;
std::wstring g_status = L"尚未检查";
std::wstring g_pageUrl = L"https://github.com/DL0702/nanyin/releases/latest";
std::wstring g_lastRemote;

DWORD RegGetDword(const wchar_t* name, DWORD def) {
  DWORD v = def, cb = sizeof(v);
  if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\nysrf", name, RRF_RT_REG_DWORD, nullptr, &v,
                   &cb) != ERROR_SUCCESS)
    return def;
  return v;
}

void RegSetDword(const wchar_t* name, DWORD v) {
  HKEY hk;
  if (RegCreateKeyW(HKEY_CURRENT_USER, L"Software\\nysrf", &hk) == ERROR_SUCCESS) {
    RegSetValueExW(hk, name, 0, REG_DWORD, (const BYTE*)&v, sizeof(v));
    RegCloseKey(hk);
  }
}

std::wstring RegGetStr(const wchar_t* name) {
  wchar_t buf[256] = {};
  DWORD cb = sizeof(buf);
  if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\nysrf", name, RRF_RT_REG_SZ, nullptr, buf, &cb) ==
      ERROR_SUCCESS)
    return buf;
  return L"";
}

void RegSetStr(const wchar_t* name, const wchar_t* val) {
  HKEY hk;
  if (RegCreateKeyW(HKEY_CURRENT_USER, L"Software\\nysrf", &hk) == ERROR_SUCCESS) {
    RegSetValueExW(hk, name, 0, REG_SZ, (const BYTE*)val, (DWORD)(wcslen(val) + 1) * 2);
    RegCloseKey(hk);
  }
}

ULONGLONG RegGetQword(const wchar_t* name, ULONGLONG def) {
  ULONGLONG v = def;
  DWORD cb = sizeof(v);
  if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\nysrf", name, RRF_RT_REG_QWORD, nullptr, &v,
                   &cb) != ERROR_SUCCESS)
    return def;
  return v;
}

void RegSetQword(const wchar_t* name, ULONGLONG v) {
  HKEY hk;
  if (RegCreateKeyW(HKEY_CURRENT_USER, L"Software\\nysrf", &hk) == ERROR_SUCCESS) {
    RegSetValueExW(hk, name, 0, REG_QWORD, (const BYTE*)&v, sizeof(v));
    RegCloseKey(hk);
  }
}

std::wstring ExeDir() {
  wchar_t path[MAX_PATH] = {};
  GetModuleFileNameW(nullptr, path, MAX_PATH);
  std::wstring s = path;
  size_t p = s.find_last_of(L'\\');
  return p == std::wstring::npos ? L"." : s.substr(0, p);
}

std::wstring ReadTextFile(const std::wstring& path) {
  HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                         FILE_ATTRIBUTE_NORMAL, nullptr);
  if (h == INVALID_HANDLE_VALUE) return L"";
  char buf[64] = {};
  DWORD n = 0;
  ReadFile(h, buf, sizeof(buf) - 1, &n, nullptr);
  CloseHandle(h);
  while (n > 0 && (buf[n - 1] == '\r' || buf[n - 1] == '\n' || buf[n - 1] == ' ')) --n;
  buf[n] = 0;
  wchar_t wide[64] = {};
  MultiByteToWideChar(CP_UTF8, 0, buf, -1, wide, 64);
  return wide;
}

std::wstring StripV(std::wstring v) {
  if (!v.empty() && (v[0] == L'v' || v[0] == L'V')) v.erase(v.begin());
  return v;
}

int CmpVersion(const std::wstring& a, const std::wstring& b) {
  const std::wstring aa = StripV(a), bb = StripV(b);
  size_t ia = 0, ib = 0;
  while (ia < aa.size() || ib < bb.size()) {
    int na = 0, nb = 0;
    while (ia < aa.size() && aa[ia] != L'.') {
      if (aa[ia] >= L'0' && aa[ia] <= L'9') na = na * 10 + (aa[ia] - L'0');
      ++ia;
    }
    while (ib < bb.size() && bb[ib] != L'.') {
      if (bb[ib] >= L'0' && bb[ib] <= L'9') nb = nb * 10 + (bb[ib] - L'0');
      ++ib;
    }
    if (na != nb) return na < nb ? -1 : 1;
    if (ia < aa.size() && aa[ia] == L'.') ++ia;
    if (ib < bb.size() && bb[ib] == L'.') ++ib;
  }
  return 0;
}

std::string JsonStringAfter(const std::string& json, const char* key, size_t from = 0) {
  const std::string pat = std::string("\"") + key + "\":\"";
  size_t p = json.find(pat, from);
  if (p == std::string::npos) return {};
  p += pat.size();
  std::string out;
  while (p < json.size() && json[p] != '"') {
    if (json[p] == '\\' && p + 1 < json.size()) {
      out.push_back(json[p + 1]);
      p += 2;
      continue;
    }
    out.push_back(json[p++]);
  }
  return out;
}

std::wstring Utf8ToWide(const std::string& s) {
  if (s.empty()) return L"";
  int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0);
  std::wstring w(n, 0);
  MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), &w[0], n);
  return w;
}

bool HttpGet(const wchar_t* host, const wchar_t* path, std::string* body, std::wstring* err) {
  HINTERNET ses = WinHttpOpen(L"nysrf-update", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                              WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
  if (!ses) {
    *err = L"无法初始化网络";
    return false;
  }
  WinHttpSetTimeouts(ses, 5000, 5000, 8000, 8000);
  HINTERNET con = WinHttpConnect(ses, host, INTERNET_DEFAULT_HTTPS_PORT, 0);
  if (!con) {
    WinHttpCloseHandle(ses);
    *err = L"无法连接更新服务器";
    return false;
  }
  HINTERNET req = WinHttpOpenRequest(con, L"GET", path, nullptr, WINHTTP_NO_REFERER,
                                     WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE);
  if (!req) {
    WinHttpCloseHandle(con);
    WinHttpCloseHandle(ses);
    *err = L"无法创建更新请求";
    return false;
  }
  const wchar_t* headers = L"Accept: application/vnd.github+json\r\n";
  BOOL ok = WinHttpSendRequest(req, headers, (DWORD)-1, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
            WinHttpReceiveResponse(req, nullptr);
  if (!ok) {
    WinHttpCloseHandle(req);
    WinHttpCloseHandle(con);
    WinHttpCloseHandle(ses);
    *err = L"更新服务器没有响应";
    return false;
  }
  DWORD status = 0, slen = sizeof(status);
  WinHttpQueryHeaders(req, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                      WINHTTP_HEADER_NAME_BY_INDEX, &status, &slen, WINHTTP_NO_HEADER_INDEX);
  if (status != 200) {
    WinHttpCloseHandle(req);
    WinHttpCloseHandle(con);
    WinHttpCloseHandle(ses);
    *err = L"更新服务器返回错误";
    return false;
  }
  body->clear();
  for (;;) {
    DWORD avail = 0;
    if (!WinHttpQueryDataAvailable(req, &avail)) break;
    if (avail == 0) break;
    std::vector<char> buf(avail);
    DWORD got = 0;
    if (!WinHttpReadData(req, buf.data(), avail, &got) || got == 0) break;
    body->append(buf.data(), got);
    if (body->size() > 512 * 1024) break;
  }
  WinHttpCloseHandle(req);
  WinHttpCloseHandle(con);
  WinHttpCloseHandle(ses);
  if (body->empty()) {
    *err = L"更新信息为空";
    return false;
  }
  return true;
}

ULONGLONG NowUnix() {
  FILETIME ft{};
  GetSystemTimeAsFileTime(&ft);
  ULARGE_INTEGER u;
  u.LowPart = ft.dwLowDateTime;
  u.HighPart = ft.dwHighDateTime;
  return (u.QuadPart - 116444736000000000ULL) / 10000000ULL;
}

struct CheckJob {
  bool manual;
};

DWORD WINAPI CheckThread(LPVOID param) {
  CheckJob* job = (CheckJob*)param;
  UpdateInfo* info = new UpdateInfo();
  info->manual = job->manual;
  info->local = UpdateLocalVersion();
  delete job;

  std::string json;
  std::wstring err;
  if (!HttpGet(L"api.github.com", L"/repos/DL0702/nanyin/releases/latest", &json, &err)) {
    info->ok = false;
    info->error = err;
  } else {
    const std::string tag = JsonStringAfter(json, "tag_name");
    info->remote = StripV(Utf8ToWide(tag));
    const size_t tagPos = json.find("\"tag_name\"");
    std::string page = JsonStringAfter(json, "html_url", tagPos == std::string::npos ? 0 : tagPos);
    if (page.find("https://github.com/DL0702/nanyin/releases/") != 0)
      page = "https://github.com/DL0702/nanyin/releases/latest";
    info->pageUrl = Utf8ToWide(page);
    size_t setup = json.find("-setup.exe");
    if (setup != std::string::npos) {
      size_t url = json.rfind("https://github.com/DL0702/nanyin/releases/download/", setup);
      if (url != std::string::npos) {
        size_t end = json.find('"', url);
        if (end != std::string::npos) info->setupUrl = Utf8ToWide(json.substr(url, end - url));
      }
    }
    if (info->remote.empty()) {
      info->ok = false;
      info->error = L"无法解析最新版本号";
    } else {
      info->ok = true;
      info->newer = CmpVersion(info->local, info->remote) < 0;
    }
  }

  if (g_main) PostMessageW(g_main, NYSRF_WM_UPDATE, 0, (LPARAM)info);
  else delete info;
  InterlockedExchange(&g_busy, 0);
  return 0;
}

void StartCheck(bool manual) {
  if (InterlockedCompareExchange(&g_busy, 1, 0) != 0) {
    if (manual) g_status = L"正在检查更新";
    return;
  }
  g_status = L"正在检查更新";
  CheckJob* job = new CheckJob{manual};
  HANDLE th = CreateThread(nullptr, 0, CheckThread, job, 0, nullptr);
  if (!th) {
    delete job;
    InterlockedExchange(&g_busy, 0);
    g_status = L"无法启动检查";
    return;
  }
  if (g_thread) CloseHandle(g_thread);
  g_thread = th;
}

}  // namespace

std::wstring UpdateLocalVersion() {
  std::wstring v = ReadTextFile(ExeDir() + L"\\version.txt");
  if (!v.empty()) return StripV(v);
  wchar_t buf[64] = {};
  DWORD cb = sizeof(buf);
  if (RegGetValueW(HKEY_LOCAL_MACHINE,
                   L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\nysrf",
                   L"DisplayVersion", RRF_RT_REG_SZ, nullptr, buf, &cb) == ERROR_SUCCESS &&
      buf[0])
    return StripV(buf);
#ifdef NYSRF_VERSION
  return NYSRF_VERSION;
#else
  return L"0.0.0";
#endif
}

bool UpdateAutoOn() { return RegGetDword(L"AutoUpdateCheck", 1) != 0; }

void UpdateSetAuto(bool on) {
  RegSetDword(L"AutoUpdateCheck", on ? 1 : 0);
  if (!g_main) return;
  KillTimer(g_main, 2);
  if (on) SetTimer(g_main, 2, 1000, nullptr);
}

const wchar_t* UpdateStatusText() { return g_status.c_str(); }

void UpdateInit(HWND mainWnd) {
  g_main = mainWnd;
  g_lastRemote = RegGetStr(L"LastSeenRelease");
  if (UpdateAutoOn()) SetTimer(mainWnd, 2, 8000, nullptr);
}

void UpdateShutdown() {
  if (g_main) KillTimer(g_main, 2);
  if (g_thread) {
    WaitForSingleObject(g_thread, 2000);
    CloseHandle(g_thread);
    g_thread = nullptr;
  }
  g_main = nullptr;
}

void UpdateOnTimer() {
  if (!g_main) return;
  KillTimer(g_main, 2);
  if (UpdateAutoOn()) {
    const ULONGLONG last = RegGetQword(L"LastUpdateCheck", 0);
    const ULONGLONG now = NowUnix();
    if (last == 0 || now < last || now - last >= 24 * 3600) UpdateCheckNow(false);
    SetTimer(g_main, 2, 60 * 60 * 1000, nullptr);
  }
}

void UpdateCheckNow(bool manual) { StartCheck(manual); }

void UpdateOpenPage() {
  const std::wstring url = g_pageUrl.empty() ? L"https://github.com/DL0702/nanyin/releases/latest"
                                             : g_pageUrl;
  ShellExecuteW(nullptr, L"open", url.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

bool UpdateProbe(UpdateInfo* out) {
  if (!out) return false;
  *out = UpdateInfo{};
  out->local = UpdateLocalVersion();
  std::string json;
  std::wstring err;
  if (!HttpGet(L"api.github.com", L"/repos/DL0702/nanyin/releases/latest", &json, &err)) {
    out->error = err;
    return false;
  }
  out->remote = StripV(Utf8ToWide(JsonStringAfter(json, "tag_name")));
  out->ok = !out->remote.empty();
  out->newer = out->ok && CmpVersion(out->local, out->remote) < 0;
  if (!out->ok) out->error = L"无法解析最新版本号";
  return out->ok;
}

void UpdateApplyResult(UpdateInfo* info) {
  if (!info) return;
  if (!info->ok) {
    g_status = info->error.empty() ? L"检查失败" : info->error;
  } else if (info->newer) {
    g_status = L"发现新版本 " + info->remote;
    g_pageUrl = info->pageUrl;
    g_lastRemote = info->remote;
    RegSetStr(L"LastSeenRelease", info->remote.c_str());
  } else {
    g_status = L"已是最新版本 " + info->local;
    g_pageUrl = info->pageUrl.empty() ? g_pageUrl : info->pageUrl;
  }
  if (info->ok) RegSetQword(L"LastUpdateCheck", NowUnix());
}
