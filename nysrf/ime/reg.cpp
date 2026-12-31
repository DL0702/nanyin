#include <windows.h>
#include <msctf.h>
#include "common/nysrf_guids.h"

extern "C" const IMAGE_DOS_HEADER __ImageBase;

// 注册分四块：COM CLSID、CTF TIP 档案、CTF 分类、反注册。
// 必须以管理员运行 regsvr32（写 HKLM）。
//
// 2026-10-14 排查结论（勿再回退到新版 API）：
//   档案注册必须走经典 API Register() + AddLanguageProfile() + EnableLanguageProfile()。
//   新版 ITfInputProcessorProfileMgr::RegisterProfile() 只写 HKLM 默认值、不写
//   HKCU 的"每用户启用位"，本机实测档案被枚举到却不会被装载/激活：
//   CTF 只会 CreateInstance 拿到 ITfTextInputProcessor，随后既不 QI
//   ITfTextInputProcessorEx 也不调 Activate/ActivateEx，键盘 sink 从不安装，
//   于是按键原样穿到应用（打出英文字母而不是汉字）。

static void GuidStr(REFGUID g, wchar_t* buf) { StringFromGUID2(g, buf, 40); }

static HRESULT WriteCLSID() {
  wchar_t path[MAX_PATH];
  GetModuleFileNameW((HMODULE)&__ImageBase, path, MAX_PATH);
  wchar_t cls[40];
  GuidStr(CLSID_NYSRF_TEXT_SERVICE, cls);
  wchar_t key[256];
  wsprintfW(key, L"CLSID\\%s", cls);
  HKEY hk = nullptr;
  if (RegCreateKeyExW(HKEY_CLASSES_ROOT, key, 0, nullptr, 0, KEY_WRITE, nullptr, &hk, nullptr) != ERROR_SUCCESS)
    return E_FAIL;
  RegSetValueExW(hk, nullptr, 0, REG_SZ, (const BYTE*)L"nysrf Text Service", sizeof(L"nysrf Text Service"));
  HKEY hk2 = nullptr;
  wsprintfW(key, L"CLSID\\%s\\InprocServer32", cls);
  if (RegCreateKeyExW(HKEY_CLASSES_ROOT, key, 0, nullptr, 0, KEY_WRITE, nullptr, &hk2, nullptr) == ERROR_SUCCESS) {
    RegSetValueExW(hk2, nullptr, 0, REG_SZ, (const BYTE*)path, (lstrlenW(path) + 1) * sizeof(wchar_t));
    RegSetValueExW(hk2, L"ThreadingModel", 0, REG_SZ, (const BYTE*)L"Apartment", sizeof(L"Apartment"));
    RegCloseKey(hk2);
  }
  RegCloseKey(hk);
  return S_OK;
}

HRESULT RegisterCom() { return WriteCLSID(); }

void UnregisterCom() {
  wchar_t cls[40];
  GuidStr(CLSID_NYSRF_TEXT_SERVICE, cls);
  wchar_t key[256];
  wsprintfW(key, L"CLSID\\%s", cls);
  RegDeleteTreeW(HKEY_CLASSES_ROOT, key);
}

HRESULT RegisterProfiles() {
  wchar_t cls[40], key[512];
  GuidStr(CLSID_NYSRF_TEXT_SERVICE, cls);
  // 整树清理，避免残留 .ime/HKL 关联或 0x0804 / 0x00000804 双档案
  wsprintfW(key, L"Software\\Microsoft\\CTF\\TIP\\%s", cls);
  RegDeleteTreeW(HKEY_LOCAL_MACHINE, key);
  RegDeleteTreeW(HKEY_CURRENT_USER, key);

  ITfInputProcessorProfiles* pip = nullptr;
  HRESULT hr = CoCreateInstance(CLSID_TF_InputProcessorProfiles, nullptr, CLSCTX_INPROC_SERVER,
                                IID_ITfInputProcessorProfiles, (void**)&pip);
  if (FAILED(hr)) return hr;
  hr = pip->Register(CLSID_NYSRF_TEXT_SERVICE);
  if (SUCCEEDED(hr)) {
    // 【图标源必须是独立的 .ico，不能拿本 DLL 自己】
    // 原来这里用 GetModuleFileNameW(&__ImageBase) 把"自己这个 DLL"当图标文件。
    // 后果：只要 DLL 被改名/换版本/清理掉（我们做版本化部署时就会），
    // LanguageProfile 里的 IconFile 就指向一个不存在的文件 ——
    // Win+Space 切换器里本输入法就变成**空白图标**（2026-12-10 用户实测）。
    // 现在优先用一个固定路径的 .ico；找不到再退回 DLL 自己（至少还有图标）。
    wchar_t iconFile[MAX_PATH] = L"";
    ULONG cchIcon = 0;
    const wchar_t* kIcoPath = L"C:\\Windows\\System32\\nysrf.ico";
    if (GetFileAttributesW(kIcoPath) != INVALID_FILE_ATTRIBUTES) {
      lstrcpynW(iconFile, kIcoPath, MAX_PATH);
      cchIcon = (ULONG)wcslen(iconFile);
    } else {
      cchIcon = GetModuleFileNameW((HMODULE)&__ImageBase, iconFile, MAX_PATH);
    }
    hr = pip->AddLanguageProfile(CLSID_NYSRF_TEXT_SERVICE, 0x0804, GUID_NYSRF_PROFILE,
                                 L"nysrf 拼音", (ULONG)wcslen(L"nysrf 拼音"), iconFile, cchIcon, 0);
  }
  // 打开"每用户启用位"（写 HKCU）；缺了它 CTF 枚举得到档案却不装载
  if (SUCCEEDED(hr))
    hr = pip->EnableLanguageProfile(CLSID_NYSRF_TEXT_SERVICE, 0x0804, GUID_NYSRF_PROFILE, TRUE);
  // 注意：**不要**再给 en-US (0x0409) 注册第二份档案。
  // 曾经加过（为了让开始菜单的 en-US 上下文也能激活），代价是 Win+Space 里会
  // 出现两个「nysrf 拼音」。现在开始菜单在 zh-CN 下也能正常装载（实测 SearchApp
  // 加载 nysrf.dll），所以只保留 0x0804；旧版本残留的 0x0409 由 Unregister 清掉。
  pip->Release();
  return hr;
}

void UnregisterProfiles() {
  ITfInputProcessorProfiles* pip = nullptr;
  if (SUCCEEDED(CoCreateInstance(CLSID_TF_InputProcessorProfiles, nullptr, CLSCTX_INPROC_SERVER,
                                 IID_ITfInputProcessorProfiles, (void**)&pip))) {
    pip->RemoveLanguageProfile(CLSID_NYSRF_TEXT_SERVICE, 0x0804, GUID_NYSRF_PROFILE);
    pip->RemoveLanguageProfile(CLSID_NYSRF_TEXT_SERVICE, 0x0409, GUID_NYSRF_PROFILE);
    pip->Unregister(CLSID_NYSRF_TEXT_SERVICE);
    pip->Release();
  }
  // 每用户状态（启用位/缓存）必须一并清掉，否则残留会让 CTF 仍认为档案存在
  wchar_t cls[40], key[512];
  GuidStr(CLSID_NYSRF_TEXT_SERVICE, cls);
  wsprintfW(key, L"Software\\Microsoft\\CTF\\TIP\\%s", cls);
  RegDeleteTreeW(HKEY_CURRENT_USER, key);
  RegDeleteTreeW(HKEY_LOCAL_MACHINE, key);
}

// 本 TIP 真正承担的类别。只注册这些：
//   · GUID_TFCAT_TIP_KEYBOARD            键盘 TIP（必须，CTF 靠它把档案归类为键盘输入法）
//   · GUID_TFCAT_DISPLAYATTRIBUTEPROVIDER 实现了 ITfDisplayAttributeProvider
//   · GUID_TFCAT_TIPCAP_*                 能力位（与搜狗/微软拼音/小狼毫实树一致）
//
// 以下"容器类"类别**绝不能**把 TIP 的 CLSID 当 item 写进去，它们装的是
// 属性/样式/类别自身的 GUID，混入 TIP CLSID 会污染 CTF 的类别索引：
//   GUID_TFCAT_CATEGORY_OF_TIP            （装 TIP_KEYBOARD / TIP_SPEECH / TIP_HANDWRITING）
//   GUID_TFCAT_PROP_AUDIODATA / PROP_INKDATA
//   GUID_TFCAT_PROPSTYLE_CUSTOM / STATIC / STATICCOMPACT
//   GUID_TFCAT_DISPLAYATTRIBUTEPROPERTY
static const GUID* const kCategories[] = {
    &GUID_TFCAT_TIP_KEYBOARD,
    &GUID_TFCAT_DISPLAYATTRIBUTEPROVIDER,
    &GUID_TFCAT_TIPCAP_SECUREMODE,
    &GUID_TFCAT_TIPCAP_UIELEMENTENABLED,
    &GUID_TFCAT_TIPCAP_INPUTMODECOMPARTMENT,
    &GUID_TFCAT_TIPCAP_COMLESS,
    &GUID_TFCAT_TIPCAP_WOW16,
    &GUID_TFCAT_TIPCAP_IMMERSIVESUPPORT,
    &GUID_TFCAT_TIPCAP_SYSTRAYSUPPORT,
    // 注意：不要把微软拼音多出的两个未公开类别（GUID_NYSRF_CAT_MS_EXTRA1/2）
    // 注册进来。实测注册后 CTF 枚举得到 TIP 却不再装载它（输入法直接不可用），
    // 去掉后恢复正常。MS 拼音能用不代表第三方 TIP 能带这两个类别。
};

// 类别注册必须走 ITfCategoryMgr：写入 Category\Category\{cat}\{clsid} 与
// Category\Item\{clsid}\{cat} 双向索引，Win+Space 才能枚举到 TIP。
// 手写裸键系统不认（M0 曾因此列表里不显示）。
HRESULT RegisterCategories() {
  // 清理旧版手工写入的错误布局与历史超集
  wchar_t cls[40], key[512];
  GuidStr(CLSID_NYSRF_TEXT_SERVICE, cls);
  wsprintfW(key, L"Software\\Microsoft\\CTF\\TIP\\%s\\Category", cls);
  RegDeleteTreeW(HKEY_LOCAL_MACHINE, key);

  ITfCategoryMgr* cat = nullptr;
  HRESULT hr = CoCreateInstance(CLSID_TF_CategoryMgr, nullptr, CLSCTX_INPROC_SERVER,
                                IID_ITfCategoryMgr, (void**)&cat);
  if (FAILED(hr)) return hr;
  for (auto c : kCategories) {
    hr = cat->RegisterCategory(CLSID_NYSRF_TEXT_SERVICE, *c, CLSID_NYSRF_TEXT_SERVICE);
    if (FAILED(hr)) break;
  }
  cat->Release();
  return hr;
}

void UnregisterCategories() {
  ITfCategoryMgr* cat = nullptr;
  if (SUCCEEDED(CoCreateInstance(CLSID_TF_CategoryMgr, nullptr, CLSCTX_INPROC_SERVER,
                                 IID_ITfCategoryMgr, (void**)&cat))) {
    for (auto c : kCategories)
      cat->UnregisterCategory(CLSID_NYSRF_TEXT_SERVICE, *c, CLSID_NYSRF_TEXT_SERVICE);
    cat->Release();
  }
  wchar_t cls[40], key[512];
  GuidStr(CLSID_NYSRF_TEXT_SERVICE, cls);
  wsprintfW(key, L"Software\\Microsoft\\CTF\\TIP\\%s", cls);
  RegDeleteTreeW(HKEY_LOCAL_MACHINE, key);
}
