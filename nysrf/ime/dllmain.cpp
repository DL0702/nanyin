#include <windows.h>
#include <cstdio>
#include <string>
#include <msctf.h>
#include <olectl.h>
#include <initguid.h> // 须在 nysrf_guids.h 之前：使 DEFINE_GUID 生成实例
#include "common/nysrf_guids.h"
#include "ime/service.h"
#include "ime/coretext_bridge.h"

HINSTANCE g_hInst = nullptr;
static LONG g_locks = 0;

extern HRESULT RegisterCom();
extern void UnregisterCom();
extern HRESULT RegisterProfiles();
extern void UnregisterProfiles();
extern HRESULT RegisterCategories();
extern void UnregisterCategories();

namespace {
class CClassFactory : public IClassFactory {
public:
  STDMETHODIMP QueryInterface(REFIID riid, void** ppv) override {
    if (!ppv) return E_INVALIDARG;
    if (riid == IID_IUnknown || riid == IID_IClassFactory) {
      *ppv = static_cast<IClassFactory*>(this);
      AddRef();
      return S_OK;
    }
    *ppv = nullptr;
    return E_NOINTERFACE;
  }
  STDMETHODIMP_(ULONG) AddRef() override { return InterlockedIncrement(&m_ref); }
  STDMETHODIMP_(ULONG) Release() override {
    LONG c = InterlockedDecrement(&m_ref);
    if (!c) delete this;
    return c;
  }
  STDMETHODIMP CreateInstance(IUnknown* outer, REFIID riid, void** ppv) override {
    if (outer) return CLASS_E_NOAGGREGATION;
    CNysrfService* svc = new CNysrfService();
    HRESULT hr = svc->QueryInterface(riid, ppv);
    svc->Release();
    return hr;
  }
  STDMETHODIMP LockServer(BOOL fLock) override {
    if (fLock) InterlockedIncrement(&g_locks);
    else InterlockedDecrement(&g_locks);
    return S_OK;
  }

private:
  LONG m_ref = 1;
};
} // namespace

STDAPI DllGetClassObject(REFCLSID rclsid, REFIID riid, void** ppv) {
  if (rclsid != CLSID_NYSRF_TEXT_SERVICE) return CLASS_E_CLASSNOTAVAILABLE;
  // AppContainer 里 DllMain 中 CreateThread 可能被拒，这里再试一次（COM 初始化阶段）
  NysrfBridgeStart(g_hInst);
  static CClassFactory factory;
  return factory.QueryInterface(riid, ppv);
}

STDAPI DllCanUnloadNow(void) {
  // 常驻不卸载：TIP 生命周期由系统管理，保持 S_FALSE 简单可靠
  return S_FALSE;
}

STDAPI DllRegisterServer(void) {
  HRESULT hr = RegisterCom();
  if (FAILED(hr)) return hr;
  BOOL com = SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED));
  if (com) {
    hr = RegisterProfiles();
    if (SUCCEEDED(hr)) hr = RegisterCategories();
    CoUninitialize();
  } else {
    hr = E_FAIL;
  }
  if (FAILED(hr)) {
    if (SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED))) {
      UnregisterCategories();
      UnregisterProfiles();
      CoUninitialize();
    }
    UnregisterCom();
  }
  return hr;
}

STDAPI DllUnregisterServer(void) {
  if (SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED))) {
    UnregisterCategories();
    UnregisterProfiles();
    CoUninitialize();
  }
  UnregisterCom();
  return S_OK;
}

// ==================== 崩溃取证（2026-12-15 终版） ====================
// 三次迭代的教训：
//  v1（2_1_80）：VEH 里用 CreateFileW / wsprintf / GetModuleHandleEx →
//                VEH 自己崩溃 → 重入 → 无限递归 → 栈溢出（崩溃栈 #00 就是它）
//  v2：只存静态变量 + 防重入，但进程要死了，没有机会落盘 ✗
//  v3（现在）：**句柄在 DllMain 里预先打开**，VEH 里只做 WriteFile + 手写十六进制。
//                不做 CreateFile、不做 wsprintf、不查模块名 —— 全是明令禁止在
//                异常上下文里碰的东西。
static HANDLE g_crashLog = INVALID_HANDLE_VALUE;
static volatile LONG g_inVeh = 0;

// 极简十六进制（不用 wsprintf；异常上下文里只做寄存器和内存操作）
static int HexStr(char* out, DWORD v, int width) {
  static const char* H = "0123456789ABCDEF";
  for (int i = width - 1; i >= 0; --i) { out[i] = H[v & 0xF]; v >>= 4; }
  return width;
}

static LONG CALLBACK NysrfVeh(PEXCEPTION_POINTERS ep) {
  if (!ep || !ep->ExceptionRecord) return EXCEPTION_CONTINUE_SEARCH;
  if (InterlockedCompareExchange(&g_inVeh, 1, 0) != 0)
    return EXCEPTION_CONTINUE_SEARCH;   // 已在内层：立刻退出，绝不再递归
  PEXCEPTION_RECORD er = ep->ExceptionRecord;
  const DWORD c = er->ExceptionCode;
  const bool fatal = (c == 0xC0000005 || c == 0xC0000409 || c == 0xC00000FD ||
                      c == 0xC000001D || c == 0xC0000094 || c == 0xC0000096);
  if (fatal && g_crashLog != INVALID_HANDLE_VALUE) {
    char buf[512];
    char* p = buf;
    *p++ = '='; *p++ = '='; *p++ = '='; *p++ = ' ';
    *p++ = 'c'; *p++ = 'o'; *p++ = 'd'; *p++ = 'e'; *p++ = '=';
    p += HexStr(p, c, 8);
    *p++ = ' '; *p++ = 'a'; *p++ = 'd'; *p++ = 'd'; *p++ = 'r'; *p++ = '=';
    p += HexStr(p, (DWORD)((uintptr_t)er->ExceptionAddress >> 32), 8);
    p += HexStr(p, (DWORD)(uintptr_t)er->ExceptionAddress, 8);
    *p++ = '\r'; *p++ = '\n';
    DWORD put = 0;
    WriteFile(g_crashLog, buf, (DWORD)(p - buf), &put, nullptr);

    void* frames[12] = {};
    USHORT nf = RtlCaptureStackBackTrace(0, 12, frames, nullptr);
    for (USHORT i = 0; i < nf; ++i) {
      char f[96];
      char* q = f;
      *q++ = ' ';
      *q++ = ' ';
      *q++ = '#';
      q += HexStr(q, i, 2);
      *q++ = ' ';
      q += HexStr(q, (DWORD)((uintptr_t)frames[i] >> 32), 8);
      q += HexStr(q, (DWORD)(uintptr_t)frames[i], 8);
      *q++ = '\r'; *q++ = '\n';
      WriteFile(g_crashLog, f, (DWORD)(q - f), &put, nullptr);
    }
  }
  InterlockedCompareExchange(&g_inVeh, 0, 1);
  return EXCEPTION_CONTINUE_SEARCH;
}

BOOL APIENTRY DllMain(HMODULE hModule, DWORD reason, LPVOID) {
  if (reason == DLL_PROCESS_ATTACH) {
    g_hInst = hModule;
    // 【已移除诊断日志】原来这里每次进程加载 DLL 都写一行到 dllmain.log。
    // Electron 类应用（如润工作）会起十几个渲染进程/子进程，每个都写一次，
    // 日志涨到 178KB。虽然只在加载时写，但和 owner.log(51MB) 叠加后非常可疑，
    // 一并移除 —— 输入法绝不能在自己的加载路径上做文件 I/O。
    // 延迟启动：DllMain 持有加载锁，直接 CreateThread 容易死锁/被拒
    HANDLE t = CreateThread(nullptr, 0, [](LPVOID) -> DWORD {
      Sleep(1500);
      NysrfBridgeStart(g_hInst);
      return 0;
    }, nullptr, 0, nullptr);
    if (t) CloseHandle(t);
  }
  if (reason == DLL_PROCESS_ATTACH) {
    g_hInst = hModule;
    DisableThreadLibraryCalls(hModule);
    // 加载金丝雀：命名内核事件（loader-lock 安全，仅 kernel32）
    HANDLE h = CreateEventW(nullptr, TRUE, TRUE, L"Global\\nysrf-tip-loaded");
    if (h) CloseHandle(h);
    // 崩溃取证：VEH 只记致命异常（0xC0000005 等）到 dll-crash.log，平时零开销
    // 句柄在这里**预先打开** —— VEH 里绝对不能再 CreateFile
    g_crashLog = CreateFileW(L"C:\\ProgramData\\nysrf\\dll-crash.log",
                             FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE,
                             nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    AddVectoredExceptionHandler(1, NysrfVeh);
  } else if (reason == DLL_PROCESS_DETACH) {
    // 记录 DLL 被卸载（= 宿主即将退出，或进程正常结束）。
    // 如果这是"闪退"的时刻，这一行就是最后的证据。
    HANDLE f = CreateFileW(L"C:\\ProgramData\\nysrf\\dll-crash.log",
                           FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE,
                           nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f != INVALID_HANDLE_VALUE) {
      char buf[256];
      int n = wsprintfA(buf, "--- DETACH pid=%lu tid=%lu (lpReserved=%d)\r\n",
                        GetCurrentProcessId(), GetCurrentThreadId(), 0);
      DWORD put = 0;
      WriteFile(f, buf, (DWORD)n, &put, nullptr);
      CloseHandle(f);
    }
  }
  return TRUE;
}
