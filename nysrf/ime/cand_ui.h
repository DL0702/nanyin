#pragma once
#include <windows.h>
#include <msctf.h>
#include <ctffunc.h>
#include <string>
#include <vector>

// TSF 系统候选窗：实现 ITfCandidateListUIElement 把候选交给系统/宿主渲染。
//
// 两条渲染路径：
//   1) 普通宿主 / CoreWindow（开始菜单）：宿主在 UIless 模式下自绘候选列表，
//      我们要做的是「把候选数据交给宿主」，而不是自己画窗口（桌面浮窗盖不过
//      开始菜单的 CoreWindow 视觉树，SetWindowBand 实测 ACCESS_DENIED）。
//   2) 搜索框（Windows 8+ 开始菜单搜索）：只有同时实现
//      ITfIntegratableCandidateListUIElement 才会被当成「搜索兼容 IME」，
//      候选才会内联显示在搜索框正下方（搜狗的位置）。
class CNysrfCandUI : public ITfCandidateListUIElementBehavior,
                     public ITfIntegratableCandidateListUIElement {
 public:
  CNysrfCandUI();

  // ITfUIElement
  STDMETHODIMP GetDescription(BSTR* pbstrDescription) override;
  STDMETHODIMP GetGUID(GUID* pguid) override;
  STDMETHODIMP Show(BOOL bShow) override;
  STDMETHODIMP IsShown(BOOL* pbShow) override;

  // ITfCandidateListUIElement
  STDMETHODIMP GetUpdatedFlags(DWORD* pdwFlags) override;
  STDMETHODIMP GetDocumentMgr(ITfDocumentMgr** ppdim) override;
  STDMETHODIMP GetCount(UINT* puCount) override;
  STDMETHODIMP GetSelection(UINT* puIndex) override;
  STDMETHODIMP GetString(UINT uIndex, BSTR* pbstr) override;
  STDMETHODIMP GetPageIndex(UINT* pIndex, UINT uSize, UINT* puPageCnt) override;
  STDMETHODIMP SetPageIndex(UINT* pIndex, UINT uPageCnt) override;
  STDMETHODIMP GetCurrentPage(UINT* puPage) override;

  // 可选接口（ITfCandidateListUIElementBehavior）
  STDMETHODIMP SetSelection(UINT nIndex) override;
  STDMETHODIMP Finalize() override;
  STDMETHODIMP Abort() override;

  // 搜索集成（Windows 8+）：宿主 QI 这个接口决定是否内联显示候选
  STDMETHODIMP SetIntegrationStyle(GUID guidIntegrationStyle) override;
  STDMETHODIMP GetSelectionStyle(
      TfIntegratableCandidateListSelectionStyle* ptfSelectionStyle) override;
  STDMETHODIMP OnKeyDown(WPARAM wParam, LPARAM lParam, BOOL* pfEaten) override;
  STDMETHODIMP ShowCandidateNumbers(BOOL* pfShow) override;
  STDMETHODIMP FinalizeExactCompositionString() override;

  // IUnknown
  STDMETHODIMP QueryInterface(REFIID riid, void** ppv) override;
  STDMETHODIMP_(ULONG) AddRef() override;
  STDMETHODIMP_(ULONG) Release() override;

  // 由服务层调用：更新内容并让系统重画
  void Update(ITfUIElementMgr* mgr, ITfDocumentMgr* dim, const std::vector<std::wstring>& cands,
              UINT sel, UINT pageSize, const std::wstring& comp);
  // 结束显示
  void End(ITfUIElementMgr* mgr);

  // 宿主是否在 UIless 模式下自己画（=BeginUIElement 把 pbShow 设成 FALSE）
  bool AppDrawing() const { return m_appDraws; }
  // 是否已进入开始菜单搜索框的集成模式
  bool SearchBox() const { return m_searchBox; }
  // 当前组合串（供 FinalizeExactCompositionString 用）
  const std::wstring& Composition() const { return m_comp; }

 private:
  ~CNysrfCandUI() = default;
  LONG m_ref = 1;
  BOOL m_shown = FALSE;
  bool m_begun = false;
  DWORD m_dwId = 0;  // 系统分配的 UI element id
  ITfDocumentMgr* m_dim = nullptr;
  std::vector<std::wstring> m_cands;
  UINT m_sel = 0;
  UINT m_page = 0;
  UINT m_pageSize = 9;
  DWORD m_updated = 0;
  bool m_appDraws = false;
  bool m_searchBox = false;
  std::wstring m_comp;
};
