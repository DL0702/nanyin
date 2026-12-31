#pragma once
#include <windows.h>
#include <msctf.h>
#include <ctffunc.h>
#include <string>
#include <vector>

// 搜索集成（Windows 8+ 开始菜单/搜索框的「IME 内联候选」路径）：
//   · 开始菜单搜索框把线程切到 UIless 模式（ITF_AE_UIELEMENTENABLEDONLY），
//     自绘候选列表，不允许 TIP 显示自己的窗口（BeginUIElement 返回 pbShow=FALSE）
//   · 但只有实现了 ITfFnSearchCandidateProvider + ITfIntegratableCandidateListUIElement
//     的 IME 才会被当成「搜索兼容」：候选内联显示在搜索框正下方（搜狗的位置）
//   · 这里实现 ITfFnSearchCandidateProvider；由 CNysrfService 作为 ITfFunctionProvider
//     用 ITfSourceSingle::AdviseSingleSink(IID_ITfFunctionProvider) 注册给 TSF
class CNysrfSearchProvider : public ITfFnSearchCandidateProvider {
 public:
  CNysrfSearchProvider();
  ~CNysrfSearchProvider();

  // 更新「当前转换候选」，GetSearchCandidates 直接返回它
  void SetCandidates(const std::vector<std::wstring>& cands);

  // IUnknown
  STDMETHODIMP QueryInterface(REFIID riid, void** ppv) override;
  STDMETHODIMP_(ULONG) AddRef() override;
  STDMETHODIMP_(ULONG) Release() override;

  // ITfFunction
  STDMETHODIMP GetDisplayName(BSTR* pbstrName) override;

  // ITfFnSearchCandidateProvider
  STDMETHODIMP GetSearchCandidates(BSTR bstrQuery, BSTR bstrApplicationId,
                                   ITfCandidateList** pplist) override;
  STDMETHODIMP SetResult(BSTR bstrQuery, BSTR bstrApplicationID, BSTR bstrResult) override;

 private:
  LONG m_ref = 1;
  CRITICAL_SECTION m_cs;
  std::vector<std::wstring> m_cands;
};
