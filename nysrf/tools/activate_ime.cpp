// activate_ime.exe：全局激活输入法（切换器同款 API）
// 用法：activate_ime.exe [clsid-guid profile-guid]，缺省 = nysrf
#include <windows.h>
#include <initguid.h>
#include <msctf.h>
#include <stdio.h>
#include "common/nysrf_guids.h"

int wmain(int argc, wchar_t** argv) {
  CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
  CLSID clsid = CLSID_NYSRF_TEXT_SERVICE;
  GUID profile = GUID_NYSRF_PROFILE;
  if (argc >= 3) {
    if (CLSIDFromString(argv[1], &clsid) != S_OK ||
        CLSIDFromString(argv[2], &profile) != S_OK) {
      printf("bad guid args\n");
      return 1;
    }
  }
  ITfInputProcessorProfileMgr* mgr = nullptr;
  HRESULT hr = CoCreateInstance(CLSID_TF_InputProcessorProfiles, nullptr, CLSCTX_INPROC_SERVER,
                                IID_ITfInputProcessorProfileMgr, (void**)&mgr);
  if (FAILED(hr)) { printf("cocreate failed %08lx\n", hr); return 1; }
  // dwProfileType: TF_PROFILETYPE_INPUTPROCESSOR = 1
  HKL hkl = nullptr;
  if (argc >= 4) {
    unsigned int v = 0;
    if (swscanf_s(argv[3], L"%x", &v) == 1) hkl = (HKL)(UINT_PTR)v;
  }
  hr = mgr->ActivateProfile(1, 0x0804, clsid, profile, hkl, 0);
  printf("ActivateProfile(%ls) hr=%08lx hkl=%p\n", argc >= 3 ? L"custom" : L"nysrf", hr,
         (void*)hkl);
  mgr->Release();
  CoUninitialize();
  return SUCCEEDED(hr) ? 0 : 1;
}
