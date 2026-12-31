// nysrf 单文件安装器（自解压 stub，不依赖 IExpress/WEXTRACT）
//
// 为什么不用 IExpress：实测在这台机器上 WEXTRACT 解压会报"不支持此系统的簇大小"
// （CAB 本身是好的，Bandizip 能完整列出内容），换 WEXTRACT 版本/参数也没用。
// 这里改成自己拼包：
//     setup.exe = setup_stub.exe（本程序）+ payload.zip + 24 字节尾部
//     尾部 = "NYSRFZP1" + uint64 zipOffset + uint64 zipSize（小端）
// 运行流程：读尾部 -> 把 zip 写到 %TEMP%\nysrf-sfx<id>\payload.zip ->
// 用系统自带 bsdtar 解压到 x\ -> 启动 x\install.ps1（脚本自己请求 UAC）。
//
// /extract 参数：只解压、不安装（调试/自检用）。
#include <windows.h>
#include <shellapi.h>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#pragma pack(push, 1)
struct Trailer {
  char magic[8];
  unsigned long long offset;
  unsigned long long size;
};
#pragma pack(pop)

static std::wstring UserLocalAppData() {
  wchar_t buf[MAX_PATH] = L"";
  DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", buf, MAX_PATH);
  if (n == 0 || n >= MAX_PATH) return L"";
  return buf;
}

static void Dbg(const wchar_t* msg, DWORD err) {
  std::wstring base = UserLocalAppData();
  if (base.empty()) return;
  std::wstring d = base + L"\\nysrf";
  CreateDirectoryW(d.c_str(), nullptr);
  HANDLE f = CreateFileW((d + L"\\setup.log").c_str(), FILE_APPEND_DATA,
                         FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_ALWAYS, 0, nullptr);
  if (f == INVALID_HANDLE_VALUE) return;
  SYSTEMTIME st{};
  GetLocalTime(&st);
  wchar_t line[512];
  int n = wsprintfW(line, L"[%02u:%02u:%02u] %s (err=%lu)\r\n", st.wHour, st.wMinute,
                    st.wSecond, msg, err);
  DWORD w = 0;
  WriteFile(f, line, (DWORD)n * sizeof(wchar_t), &w, nullptr);
  CloseHandle(f);
}

static void Fail(const wchar_t* msg) {
  Dbg(msg, GetLastError());
  MessageBoxW(nullptr, msg, L"nysrf 安装程序", MB_ICONERROR | MB_OK);
}

static bool RunHidden(const std::wstring& cmdline, DWORD* exitCode) {
  STARTUPINFOW si{};
  si.cb = sizeof(si);
  si.dwFlags = STARTF_USESHOWWINDOW;
  si.wShowWindow = SW_HIDE;
  PROCESS_INFORMATION pi{};
  std::wstring buf = cmdline;
  if (!CreateProcessW(nullptr, buf.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW,
                      nullptr, nullptr, &si, &pi))
    return false;
  WaitForSingleObject(pi.hProcess, INFINITE);
  if (exitCode) GetExitCodeProcess(pi.hProcess, exitCode);
  CloseHandle(pi.hThread);
  CloseHandle(pi.hProcess);
  return true;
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

int WINAPI wWinMain(HINSTANCE, HINSTANCE, LPWSTR, int) {
  wchar_t self[MAX_PATH];
  if (!GetModuleFileNameW(nullptr, self, MAX_PATH)) {
    Fail(L"无法获取安装包路径");
    return 1;
  }
  // 本程序是 GUI 子系统（没有控制台）：先自己提权再解压/启动界面，
  // 这样只会弹 UAC，不会出现 PowerShell 黑窗闪一下。
  if (!IsElevated()) {
    std::wstring cmd = GetCommandLineW();
    std::wstring params;
    if (!cmd.empty() && cmd[0] == L'"') {
      size_t e = cmd.find(L'"', 1);
      if (e != std::wstring::npos) params = cmd.substr(e + 1);
    } else {
      size_t sp = cmd.find(L' ');
      if (sp != std::wstring::npos) params = cmd.substr(sp + 1);
    }
    SHELLEXECUTEINFOW sei{};
    sei.cbSize = sizeof(sei);
    sei.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_FLAG_NO_UI;
    sei.lpVerb = L"runas";
    sei.lpFile = self;
    sei.lpParameters = params.empty() ? nullptr : params.c_str();
    sei.nShow = SW_HIDE;
    if (ShellExecuteExW(&sei)) {
      if (sei.hProcess) CloseHandle(sei.hProcess);
      return 0;
    }
    return 0;
  }
  HANDLE h = CreateFileW(self, GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
  if (h == INVALID_HANDLE_VALUE) {
    Fail(L"无法打开安装包");
    return 1;
  }
  LARGE_INTEGER fsize{};
  GetFileSizeEx(h, &fsize);
  if (fsize.QuadPart < (LONGLONG)sizeof(Trailer)) {
    CloseHandle(h);
    Fail(L"安装包不完整");
    return 1;
  }
  // 查找包尾标记：签名后的 setup.exe 会在尾部追加 Authenticode 签名，
  // 标记不再固定在最后 24 字节，所以在文件末尾一段里倒着找 NYSRFZP1/NYSRFUP1，
  // 并校验 offset+size 正好落在标记处。
  Trailer tr{};
  bool foundTrailer = false;
  {
    const DWORD kTail = 256 * 1024;
    DWORD toRead = (DWORD)(fsize.QuadPart < kTail ? fsize.QuadPart : kTail);
    std::vector<unsigned char> tail(toRead);
    LARGE_INTEGER pos{};
    pos.QuadPart = fsize.QuadPart - toRead;
    SetFilePointerEx(h, pos, nullptr, FILE_BEGIN);
    DWORD got = 0;
    if (ReadFile(h, tail.data(), toRead, &got, nullptr) && got == toRead) {
      unsigned long long base = (unsigned long long)(fsize.QuadPart - toRead);
      for (int i = (int)toRead - (int)sizeof(Trailer); i >= 0; --i) {
        const unsigned char* q = tail.data() + i;
        if (memcmp(q, "NYSRFZP1", 8) != 0 && memcmp(q, "NYSRFUP1", 8) != 0) continue;
        Trailer cand{};
        memcpy(&cand, q, sizeof(cand));
        if (cand.size == 0) continue;
        if (cand.offset + cand.size != base + (unsigned long long)i) continue;
        tr = cand;
        foundTrailer = true;
        break;
      }
    }
  }
  const bool isInstall = foundTrailer && memcmp(tr.magic, "NYSRFZP1", 8) == 0;
  const bool isUninstall = foundTrailer && memcmp(tr.magic, "NYSRFUP1", 8) == 0;
  if (!foundTrailer || (!isInstall && !isUninstall)) {
    CloseHandle(h);
    Fail(L"安装包格式不正确（不是 nysrf 安装包）");
    return 1;
  }

  std::string zip;
  zip.resize((size_t)tr.size);
  LARGE_INTEGER pos{};
  pos.QuadPart = (LONGLONG)tr.offset;
  SetFilePointerEx(h, pos, nullptr, FILE_BEGIN);
  size_t total = 0;
  while (total < zip.size()) {
    DWORD n = 0;
    if (!ReadFile(h, &zip[total], (DWORD)(zip.size() - total), &n, nullptr) || n == 0) break;
    total += n;
  }
  CloseHandle(h);
  if (total != zip.size()) {
    Fail(L"读取安装包失败");
    return 1;
  }

  // 卸载模式：如果在安装目录里运行，先把自己复制到 %TEMP% 再启动，
  // 否则卸载脚本删目录时删不掉正在运行的 uninstall.exe。
  if (isUninstall) {
    wchar_t tmpDir[MAX_PATH] = L"";
    GetTempPathW(MAX_PATH, tmpDir);
    if (_wcsnicmp(self, tmpDir, (int)wcslen(tmpDir)) != 0) {
      std::wstring dst = std::wstring(tmpDir) + L"nysrf-uninstaller-" + std::to_wstring(GetTickCount64()) + L".exe";
      if (CopyFileW(self, dst.c_str(), FALSE)) {
        std::wstring sd = self;
        size_t slash = sd.find_last_of(L"\\/");
        if (slash != std::wstring::npos) sd = sd.substr(0, slash);
        SetEnvironmentVariableW(L"NYSRF_INSTALL_DIR", sd.c_str());
        std::wstring cmd = L"\"" + dst + L"\"";
        STARTUPINFOW rsi{};
        rsi.cb = sizeof(rsi);
        PROCESS_INFORMATION rpi{};
        std::wstring rbuf = cmd;
        if (CreateProcessW(nullptr, rbuf.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &rsi, &rpi)) {
          CloseHandle(rpi.hThread);
          // 等临时副本（界面 + 卸载脚本）全部结束再退出：
          // 否则 PCA（程序兼容性助手）看到 uninstall.exe 秒退、卸载项还在，会弹“可能未正确卸载”
          WaitForSingleObject(rpi.hProcess, INFINITE);
          DWORD code = 0;
          GetExitCodeProcess(rpi.hProcess, &code);
          CloseHandle(rpi.hProcess);
          return (int)code;
        }
      }
    }
  }

  // 工作目录：优先 %TEMP%，不可写时退到 %LOCALAPPDATA%\nysrf，再退到 exe 同目录。
  // （在受限沙箱里启动时 %TEMP% 可能不可写，但用户双击安装不受影响。）
  const std::wstring id = std::to_wstring(GetTickCount64());
  std::vector<std::wstring> bases;
  {
    wchar_t tmp[MAX_PATH] = L"";
    if (GetTempPathW(MAX_PATH, tmp) > 0) bases.push_back(tmp);
    std::wstring lad = UserLocalAppData();
    if (!lad.empty()) bases.push_back(lad + L"\\nysrf");
    wchar_t selfDir[MAX_PATH] = L"";
    wcscpy_s(selfDir, self);
    std::wstring sd = selfDir;
    size_t slash = sd.find_last_of(L"\\/");
    if (slash != std::wstring::npos) bases.push_back(sd.substr(0, slash));
  }
  HANDLE z = INVALID_HANDLE_VALUE;
  std::wstring dir, zipPath;
  for (const auto& base : bases) {
    std::wstring d = base + (base.back() == L'\\' ? L"" : L"\\") + L"nysrf-sfx" + id;
    CreateDirectoryW(d.c_str(), nullptr);
    std::wstring zp = d + L"\\payload.zip";
    HANDLE h = CreateFileW(zp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
    if (h != INVALID_HANDLE_VALUE) {
      z = h;
      dir = d;
      zipPath = zp;
      break;
    }
    Dbg((L"workdir failed: " + d).c_str(), GetLastError());
  }
  if (z == INVALID_HANDLE_VALUE) {
    Fail(L"无法写入临时文件");
    return 1;
  }
  Dbg((L"workdir=" + dir).c_str(), 0);
  DWORD wr = 0;
  WriteFile(z, zip.data(), (DWORD)zip.size(), &wr, nullptr);
  CloseHandle(z);
  if (wr != (DWORD)zip.size()) {
    Fail(L"写入安装包失败");
    return 1;
  }

  std::wstring xdir = dir + L"\\x";
  CreateDirectoryW(xdir.c_str(), nullptr);

  // Windows 10 1803+ 自带 bsdtar，能直接解 zip
  DWORD rc = 1;
  std::wstring tarCmd = L"\"C:\\Windows\\System32\\tar.exe\" -xf \"" + zipPath + L"\" -C \"" + xdir + L"\"";
  if (!RunHidden(tarCmd, &rc) || rc != 0) {
    std::wstring ps = L"powershell.exe -NoProfile -ExecutionPolicy Bypass -Command \"Expand-Archive -Path '" +
                      zipPath + L"' -DestinationPath '" + xdir + L"' -Force\"";
    if (!RunHidden(ps, &rc) || rc != 0) {
      Fail(L"解压安装包失败");
      return 1;
    }
  }

  // 优先图形安装界面（install-ui.ps1），没有再退回命令行版
  // 原生界面：payload 根目录带 installer_ui.exe 时优先用它（不再需要 PowerShell 窗体）
  std::wstring uiExe = xdir + L"\\installer_ui.exe";
  if (GetFileAttributesW(uiExe.c_str()) != INVALID_FILE_ATTRIBUTES) {
    std::wstring cmd = L"\"" + uiExe + L"\" /dir:\"" + xdir + L"\"";
    if (isUninstall) cmd += L" /uninstall";
    STARTUPINFOW si2{};
    si2.cb = sizeof(si2);
    PROCESS_INFORMATION pi2{};
    std::wstring buf2 = cmd;
    if (CreateProcessW(nullptr, buf2.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si2, &pi2)) {
      CloseHandle(pi2.hThread);
      CloseHandle(pi2.hProcess);
      return 0;
    }
  }
  std::wstring ui = xdir + (isUninstall ? L"\\uninstall-ui.ps1" : L"\\install-ui.ps1");
  std::wstring inst = xdir + (isUninstall ? L"\\uninstall.ps1" : L"\\install.ps1");
  std::wstring target = (GetFileAttributesW(ui.c_str()) != INVALID_FILE_ATTRIBUTES) ? ui : inst;
  if (GetFileAttributesW(target.c_str()) == INVALID_FILE_ATTRIBUTES) {
    Fail(L"安装脚本缺失（解压不完整）");
    return 1;
  }

  if (wcsstr(GetCommandLineW(), L"/extract") != nullptr) {
    // 自检模式：把解压目录写到 %LOCALAPPDATA%\nysrf\last.txt 后退出
    std::wstring lad = UserLocalAppData();
    if (!lad.empty()) CreateDirectoryW((lad + L"\\nysrf").c_str(), nullptr);
    std::wstring marker = lad + L"\\nysrf\\last.txt";
    HANDLE m = CreateFileW(marker.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
    if (m != INVALID_HANDLE_VALUE) {
      int n = WideCharToMultiByte(CP_UTF8, 0, xdir.c_str(), -1, nullptr, 0, nullptr, nullptr);
      std::string u;
      u.resize(n > 0 ? n : 0);
      if (n > 0) WideCharToMultiByte(CP_UTF8, 0, xdir.c_str(), -1, &u[0], n, nullptr, nullptr);
      DWORD w2 = 0;
      WriteFile(m, u.data(), (DWORD)u.size(), &w2, nullptr);
      CloseHandle(m);
    }
    return 0;
  }

  // WindowStyle Hidden + CREATE_NO_WINDOW：图形安装界面不应带出黑色控制台窗口
  std::wstring run = L"powershell.exe -NoProfile -WindowStyle Hidden -ExecutionPolicy Bypass -File \"" + target + L"\"";
  STARTUPINFOW si{};
  si.cb = sizeof(si);
  PROCESS_INFORMATION pi{};
  std::wstring buf = run;
  if (!CreateProcessW(nullptr, buf.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) {
    Fail(L"无法启动安装脚本");
    return 1;
  }
  CloseHandle(pi.hThread);
  CloseHandle(pi.hProcess);
  return 0;
}
