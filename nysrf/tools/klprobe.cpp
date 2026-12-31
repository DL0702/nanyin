// klprobe.exe：诊断 E0010804 布局加载失败原因
#include <windows.h>
#include <immdev.h>
#include <stdio.h>

int main() {
  SetConsoleOutputCP(65001);
  if (!AttachConsole(ATTACH_PARENT_PROCESS)) AllocConsole();
  SetLastError(0);
  HKL h = LoadKeyboardLayoutW(L"E0200804", KLF_ACTIVATE);
  DWORD e = GetLastError();
  printf("immediate err=%lu\n", e);
  wchar_t msg[512] = L"";
  FormatMessageW(FORMAT_MESSAGE_FROM_SYSTEM, nullptr, e, 0, msg, 512, nullptr);
  char u[512];
  WideCharToMultiByte(CP_UTF8, 0, msg, -1, u, sizeof(u), nullptr, nullptr);
  printf("LoadKeyboardLayout(E0010804) = %p, err=%lu, msg=%s\n", (void*)h, e, u);

  // 对照：加载系统已有布局
  SetLastError(0);
  HKL h2 = LoadKeyboardLayoutW(L"00000409", KLF_ACTIVATE);
  printf("LoadKeyboardLayout(00000409) = %p, err=%lu\n", (void*)h2, GetLastError());

  // 直接加载 .ime 模块并调用 ImeInquire 验证
  HMODULE m = LoadLibraryW(L"C:\\Windows\\System32\\nysrf.ime");
  printf("LoadLibrary(nysrf.ime) = %p\n", (void*)m);
  if (m) {
    typedef BOOL(WINAPI * FnInquire)(LPIMEINFO, LPWSTR, DWORD);
    FnInquire fi = (FnInquire)GetProcAddress(m, "ImeInquire");
    printf("ImeInquire export = %p\n", (void*)fi);
    if (fi) {
      IMEINFO info = {};
      wchar_t uicls[16] = L"";
      BOOL ok = fi(&info, uicls, 0);
      printf("ImeInquire ok=%d uiClass=%ls prop=0x%08lx\n", ok, uicls, info.fdwProperty);
    }
  }
  return 0;
}
