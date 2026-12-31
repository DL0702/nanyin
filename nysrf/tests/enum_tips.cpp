// 诊断：枚举 TSF 对 0x0804 眼中的全部语言档案，验证 nysrf 是否被 CTF 接受
#include <windows.h>
#include <msctf.h>
#include <stdio.h>

int main() {
  CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
  ITfInputProcessorProfiles* pip = nullptr;
  HRESULT hr = CoCreateInstance(CLSID_TF_InputProcessorProfiles, nullptr, CLSCTX_INPROC_SERVER,
                                IID_ITfInputProcessorProfiles, (void**)&pip);
  if (FAILED(hr)) { printf("CoCreate failed %08lx\n", hr); return 1; }
  IEnumTfLanguageProfiles* pen = nullptr;
  hr = pip->EnumLanguageProfiles(0x0804, &pen);
  if (FAILED(hr)) { printf("EnumLanguageProfiles failed %08lx\n", hr); return 1; }
  TF_LANGUAGEPROFILE arr[32];
  ULONG fetched = 0;
  int total = 0;
  while (pen->Next(32, arr, &fetched) == S_OK || fetched > 0) {
    for (ULONG i = 0; i < fetched; ++i) {
      wchar_t wc[64], wp[64], wk[64];
      char c[64], p[64], k[64];
      StringFromGUID2(arr[i].clsid, wc, 64);
      StringFromGUID2(arr[i].guidProfile, wp, 64);
      StringFromGUID2(arr[i].catid, wk, 64);
      WideCharToMultiByte(CP_ACP, 0, wc, -1, c, 64, nullptr, nullptr);
      WideCharToMultiByte(CP_ACP, 0, wp, -1, p, 64, nullptr, nullptr);
      WideCharToMultiByte(CP_ACP, 0, wk, -1, k, 64, nullptr, nullptr);
      printf("%s cls=%s prof=%s cat=%s\n", arr[i].fActive ? "[act]" : "[   ]", c, p, k);
      total++;
    }
  }
  printf("total=%d\n", total);
  pen->Release();
  pip->Release();
  CoUninitialize();
  return 0;
}
