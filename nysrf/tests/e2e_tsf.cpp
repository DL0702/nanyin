// TSF 全链路自检：本进程激活 nysrf → 编辑框 → 模拟按键 → 读回上屏文本
// 用法：build\Release\e2e_tsf.exe（会短暂弹出一个测试窗口并自动输入）
#include <windows.h>
#include <initguid.h>
#include <msctf.h>
#include <stdio.h>
#include "common/nysrf_guids.h"

static HWND g_edit = nullptr;
static ITfThreadMgr* g_ptm = nullptr;

static void Pump(int ms) {
  DWORD start = GetTickCount();
  MSG m;
  while (GetTickCount() - start < (DWORD)ms) {
    while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) {
      TranslateMessage(&m);
      DispatchMessageW(&m);
    }
    Sleep(10);
  }
}

static void TapKey(WORD vk) {
  INPUT in[2] = {};
  in[0].type = INPUT_KEYBOARD;
  in[0].ki.wVk = vk;
  in[1].type = INPUT_KEYBOARD;
  in[1].ki.wVk = vk;
  in[1].ki.dwFlags = KEYEVENTF_KEYUP;
  SendInput(2, in, sizeof(INPUT));
}

static void TypeAscii(const char* s) {
  for (const char* p = s; *p; ++p) {
    TapKey((WORD)(*p - 32)); // 'a'..'z' → VK
    Pump(60);
  }
}

int main() {
  SetConsoleOutputCP(65001);
  if (!AttachConsole(ATTACH_PARENT_PROCESS)) AllocConsole();
  HRESULT hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
  if (FAILED(hr)) { printf("[FAIL] CoInitialize %08lx\n", hr); return 1; }

  // 0) 显式激活线程管理器：使本进程成为 TSF-aware 应用（标准 TSF 应用形态）
  hr = CoCreateInstance(CLSID_TF_ThreadMgr, nullptr, CLSCTX_INPROC_SERVER, IID_ITfThreadMgr,
                        (void**)&g_ptm);
  if (FAILED(hr)) { printf("[FAIL] TF_ThreadMgr %08lx\n", hr); return 1; }
  ITfThreadMgrEx* ptmEx = nullptr;
  TfClientId myTid = 0;
  if (SUCCEEDED(g_ptm->QueryInterface(IID_ITfThreadMgrEx, (void**)&ptmEx)) && ptmEx) {
    hr = ptmEx->ActivateEx(&myTid, 0);
    ptmEx->Release();
  } else {
    hr = g_ptm->Activate(&myTid);
  }
  printf("[%s] ThreadMgr ActivateEx hr=%08lx tid=%lu\n", SUCCEEDED(hr) ? "ok" : "FAIL", hr, myTid);
  if (FAILED(hr)) return 1;

  // 1) 先建窗口 + 编辑框并聚焦（模拟真实场景：应用先在前台）
  WNDCLASSEXW wc{};
  wc.cbSize = sizeof(wc);
  wc.lpfnWndProc = DefWindowProcW;
  wc.lpszClassName = L"nysrf_e2e_host";
  wc.hInstance = GetModuleHandleW(nullptr);
  RegisterClassExW(&wc);
  HWND host = CreateWindowExW(0, L"nysrf_e2e_host", L"nysrf e2e", WS_OVERLAPPEDWINDOW,
                              40, 40, 420, 160, nullptr, nullptr, wc.hInstance, nullptr);
  g_edit = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"",
                           WS_CHILD | WS_VISIBLE | WS_TABSTOP,
                           8, 8, 380, 28, host, (HMENU)1, wc.hInstance, nullptr);
  ShowWindow(host, SW_SHOWNOACTIVATE);
  SetForegroundWindow(host);
  SetFocus(g_edit);
  Pump(400);
  printf("[ok] window focused\n");
  printf("[info] GetKeyboardLayout(0) before activate = %08llx\n",
         (unsigned long long)GetKeyboardLayout(0));

  // 2) 激活输入法到当前线程（应用聚焦后切换输入法）
  //    命令行参数 "mspin"：激活微软拼音作对照组
  bool useMspin = GetCommandLineW() && wcsstr(GetCommandLineW(), L"mspin") != nullptr;
  CLSID targetClsid{};
  GUID targetProfile{};
  if (!useMspin) {
    // 探针：直接 CoCreateInstance 我们的 TIP，验证 COM 类可用性
    IUnknown* unk = nullptr;
    HRESULT hrcc = CoCreateInstance(CLSID_NYSRF_TEXT_SERVICE, nullptr, CLSCTX_INPROC_SERVER,
                                    IID_ITfTextInputProcessor, (void**)&unk);
    printf("[%s] CoCreateInstance(nysrf) hr=%08lx\n", SUCCEEDED(hrcc) ? "ok" : "FAIL", hrcc);
    if (unk) unk->Release();
  }
  if (useMspin) {
    CLSIDFromString(L"{81D4E9C9-1D3B-41BC-9E6C-4B40BF79E35E}", &targetClsid);
    CLSIDFromString(L"{FA550B04-5AD7-411F-A5AC-CA038EC515D7}", &targetProfile);
    printf("[info] 对照组：微软拼音\n");
  } else {
    targetClsid = CLSID_NYSRF_TEXT_SERVICE;
    targetProfile = GUID_NYSRF_PROFILE;
  }
  ITfInputProcessorProfiles* pip = nullptr;
  hr = CoCreateInstance(CLSID_TF_InputProcessorProfiles, nullptr, CLSCTX_INPROC_SERVER,
                        IID_ITfInputProcessorProfiles, (void**)&pip);
  if (FAILED(hr)) { printf("[FAIL] profiles mgr %08lx\n", hr); return 1; }
  hr = pip->ActivateLanguageProfile(targetClsid, 0x0804, targetProfile);
  printf("[%s] ActivateLanguageProfile hr=%08lx\n", SUCCEEDED(hr) ? "ok" : "FAIL", hr);
  if (FAILED(hr)) return 1;
  // 线程键盘布局 HKL：观察 OS 层是否真的切换了键盘
  printf("[info] GetKeyboardLayout(0) after activate = %08llx\n",
         (unsigned long long)GetKeyboardLayout(0));
  LANGID al = 0;
  GUID ap{};
  hr = pip->GetActiveLanguageProfile(CLSID_NYSRF_TEXT_SERVICE, &al, &ap);
  printf("[%s] GetActiveLanguageProfile hr=%08lx active=%d\n", SUCCEEDED(hr) ? "ok" : "warn", hr,
         SUCCEEDED(hr));
  Pump(300);
  // 强制一次真实焦点切换（激活后 TIP 在下一次焦点变更时才被装载）
  SetFocus(g_edit); // 仍是同一控件，先移开再回来
  HWND edit2 = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"",
                               WS_CHILD | WS_VISIBLE | WS_TABSTOP,
                               8, 44, 380, 28, host, (HMENU)2, wc.hInstance, nullptr);
  ShowWindow(edit2, SW_SHOWNOACTIVATE);
  SetFocus(edit2);
  Pump(200);
  SetFocus(edit2);
  Pump(500);

  // 3) 模拟打字 nihao + 空格
  TypeAscii("nihao");
  Pump(300);
  wchar_t mid[256] = L"";
  GetWindowTextW(g_edit, mid, 256);
  {
    char u[512];
    WideCharToMultiByte(CP_UTF8, 0, mid, -1, u, sizeof(u), nullptr, nullptr);
    printf("[info] after letters: \"%s\"\n", u);
  }
  TapKey(VK_SPACE);
  Pump(500);

  // 3b) 数字键 / 退格键 单独验证（用户实测 WPS 里这两个键失效过）
  //     直接往 edit2 里打 "56"，再按一次退格，读回应为 "5"
  SetFocus(edit2);
  Pump(200);
  TapKey('5');
  Pump(200);
  TapKey('6');
  Pump(300);
  wchar_t digits[256] = L"";
  GetWindowTextW(edit2, digits, 256);
  {
    char dz[512];
    WideCharToMultiByte(CP_UTF8, 0, digits, -1, dz, sizeof(dz), nullptr, nullptr);
    printf("[info] after digits 56: \"%s\"\n", dz);
  }
  TapKey(VK_BACK);
  Pump(400);
  wchar_t afterBack[256] = L"";
  GetWindowTextW(edit2, afterBack, 256);
  {
    char ab[512];
    WideCharToMultiByte(CP_UTF8, 0, afterBack, -1, ab, sizeof(ab), nullptr, nullptr);
    printf("[info] after backspace: \"%s\"\n", ab);
  }

  // 4) 读回结果
  wchar_t text[256] = L"";
  GetWindowTextW(g_edit, text, 256);
  wchar_t text2[256] = L"";
  GetWindowTextW(edit2, text2, 256);
  char u[512], u2[512];
  WideCharToMultiByte(CP_UTF8, 0, text, -1, u, sizeof(u), nullptr, nullptr);
  WideCharToMultiByte(CP_UTF8, 0, text2, -1, u2, sizeof(u2), nullptr, nullptr);
  bool passCjk = wcsstr(text2, L"你好") != nullptr;
  // 数字断言要读**退格之前**的快照（digits），不是最终文本：
  // 最终文本里 56 已被退格删成 5，拿它去断言 "56" 必然失败。
  bool passDigits = wcsstr(digits, L"56") != nullptr;
  bool passBack = (wcsstr(afterBack, L"56") == nullptr) && (wcsstr(afterBack, L"5") != nullptr);
  bool pass = passCjk && passDigits && passBack;
  printf("[%s] edit1=\"%s\" edit2=\"%s\"  cjk=%d digits=%d back=%d\n",
         pass ? "PASS" : "FAIL", u, u2, passCjk ? 1 : 0, passDigits ? 1 : 0, passBack ? 1 : 0);
  pip->Release();
  if (g_ptm) {
    g_ptm->Deactivate();
    g_ptm->Release();
  }
  return pass ? 0 : 1;
}
