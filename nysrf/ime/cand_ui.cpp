// cand_ui.cpp — ITfCandidateListUIElement / ITfIntegratableCandidateListUIElement
#include "ime/cand_ui.h"

#include <cstdarg>
#include <new>

extern void NysrfDbgLog(const wchar_t* what);

namespace {
// 候选 UI 的 GUID（固定值即可，系统用它区分不同 UI 元素）
const GUID kCandUiGuid = {0x7b1a3f10, 0x8d2e, 0x4c91, {0x9a, 0x55, 0x11, 0x22, 0x33, 0x44, 0x55, 0x66}};

void CLog(const wchar_t* fmt, ...) {
  wchar_t buf[256];
  va_list ap;
  va_start(ap, fmt);
  _vsnwprintf_s(buf, _TRUNCATE, fmt, ap);
  va_end(ap);
  NysrfDbgLog(buf);
}

// 应用会高频调用这些方法，限制日志条数（排查完可删）
LONG g_calls = 0;
bool LogCalls() { return InterlockedIncrement(&g_calls) <= 80; }
}  // namespace

CNysrfCandUI::CNysrfCandUI() {}

// ---- IUnknown ----
STDMETHODIMP CNysrfCandUI::QueryInterface(REFIID riid, void** ppv) {
  if (!ppv) return E_INVALIDARG;
  *ppv = nullptr;
  if (riid == IID_IUnknown || riid == IID_ITfUIElement) {
    *ppv = static_cast<ITfUIElement*>(this);
  } else if (riid == IID_ITfCandidateListUIElement) {
    *ppv = static_cast<ITfCandidateListUIElement*>(this);
  } else if (riid == IID_ITfCandidateListUIElementBehavior) {
    *ppv = static_cast<ITfCandidateListUIElementBehavior*>(this);
  } else if (riid == IID_ITfIntegratableCandidateListUIElement) {
    *ppv = static_cast<ITfIntegratableCandidateListUIElement*>(this);
  } else {
    return E_NOINTERFACE;
  }
  AddRef();
  return S_OK;
}

STDMETHODIMP_(ULONG) CNysrfCandUI::AddRef() { return InterlockedIncrement(&m_ref); }

STDMETHODIMP_(ULONG) CNysrfCandUI::Release() {
  LONG c = InterlockedDecrement(&m_ref);
  if (!c) delete this;
  return c;
}

// ---- ITfUIElement ----
STDMETHODIMP CNysrfCandUI::GetDescription(BSTR* pbstr) {
  if (!pbstr) return E_INVALIDARG;
  *pbstr = SysAllocString(L"nysrf 候选");
  return S_OK;
}

STDMETHODIMP CNysrfCandUI::GetGUID(GUID* pguid) {
  if (!pguid) return E_INVALIDARG;
  *pguid = kCandUiGuid;
  return S_OK;
}

STDMETHODIMP CNysrfCandUI::Show(BOOL bShow) {
  m_shown = bShow ? TRUE : FALSE;
  if (LogCalls()) CLog(L"[candui] Show(%d)", (int)bShow);
  return S_OK;
}

STDMETHODIMP CNysrfCandUI::IsShown(BOOL* pbShow) {
  if (!pbShow) return E_INVALIDARG;
  *pbShow = m_shown;
  if (LogCalls()) CLog(L"[candui] IsShown -> %d", (int)m_shown);
  return S_OK;
}

// ---- ITfCandidateListUIElement ----
STDMETHODIMP CNysrfCandUI::GetUpdatedFlags(DWORD* pdwFlags) {
  if (!pdwFlags) return E_INVALIDARG;
  *pdwFlags = m_updated;
  return S_OK;
}

STDMETHODIMP CNysrfCandUI::GetDocumentMgr(ITfDocumentMgr** ppdim) {
  if (!ppdim) return E_INVALIDARG;
  *ppdim = m_dim;
  if (m_dim) m_dim->AddRef();
  return S_OK;
}

STDMETHODIMP CNysrfCandUI::GetCount(UINT* puCount) {
  if (!puCount) return E_INVALIDARG;
  *puCount = (UINT)m_cands.size();
  if (LogCalls()) CLog(L"[candui] GetCount -> %u", *puCount);
  return S_OK;
}

STDMETHODIMP CNysrfCandUI::GetSelection(UINT* puIndex) {
  if (!puIndex) return E_INVALIDARG;
  *puIndex = m_sel;
  if (LogCalls()) CLog(L"[candui] GetSelection -> %u", m_sel);
  return S_OK;
}

STDMETHODIMP CNysrfCandUI::GetString(UINT uIndex, BSTR* pbstr) {
  if (!pbstr) return E_INVALIDARG;
  if (uIndex >= m_cands.size()) return E_INVALIDARG;
  *pbstr = SysAllocString(m_cands[uIndex].c_str());
  if (LogCalls()) CLog(L"[candui] GetString(%u) -> %s", uIndex, m_cands[uIndex].c_str());
  return S_OK;
}

// 单页即可：把每页起始索引写成 0, pageSize, 2*pageSize...
STDMETHODIMP CNysrfCandUI::GetPageIndex(UINT* pIndex, UINT uSize, UINT* puPageCnt) {
  if (!puPageCnt) return E_INVALIDARG;
  UINT total = (UINT)m_cands.size();
  UINT pages = (m_pageSize ? (total + m_pageSize - 1) / m_pageSize : 1);
  if (!pages) pages = 1;
  *puPageCnt = pages;
  if (pIndex) {
    UINT n = uSize < pages ? uSize : pages;
    for (UINT i = 0; i < n; ++i) pIndex[i] = i * m_pageSize;
  }
  return S_OK;
}

STDMETHODIMP CNysrfCandUI::SetPageIndex(UINT* pIndex, UINT uPageCnt) {
  (void)pIndex;
  (void)uPageCnt;
  return S_OK;
}

STDMETHODIMP CNysrfCandUI::GetCurrentPage(UINT* puPage) {
  if (!puPage) return E_INVALIDARG;
  *puPage = m_page;
  return S_OK;
}

// ---- ITfCandidateListUIElementBehavior（用户点选时回调）----
STDMETHODIMP CNysrfCandUI::SetSelection(UINT nIndex) {
  if (nIndex < m_cands.size()) m_sel = nIndex;
  CLog(L"[candui] SetSelection(%u)", nIndex);
  return S_OK;
}

STDMETHODIMP CNysrfCandUI::Finalize() { return S_OK; }

STDMETHODIMP CNysrfCandUI::Abort() { return S_OK; }

// ---- 搜索集成（Windows 8+ 开始菜单搜索框）----
STDMETHODIMP CNysrfCandUI::SetIntegrationStyle(GUID guidIntegrationStyle) {
  m_searchBox = IsEqualGUID(guidIntegrationStyle, GUID_INTEGRATIONSTYLE_SEARCHBOX) ? true : false;
  CLog(L"[candui] SetIntegrationStyle searchbox=%d", (int)m_searchBox);
  return S_OK;
}

STDMETHODIMP CNysrfCandUI::GetSelectionStyle(
    TfIntegratableCandidateListSelectionStyle* ptfSelectionStyle) {
  if (!ptfSelectionStyle) return E_INVALIDARG;
  *ptfSelectionStyle = STYLE_ACTIVE_SELECTION;
  CLog(L"[candui] GetSelectionStyle -> ACTIVE");
  return S_OK;
}

STDMETHODIMP CNysrfCandUI::OnKeyDown(WPARAM wParam, LPARAM lParam, BOOL* pfEaten) {
  if (pfEaten) *pfEaten = FALSE;
  if (LogCalls()) CLog(L"[candui] OnKeyDown vk=%u", (unsigned)wParam);
  return S_OK;
}

STDMETHODIMP CNysrfCandUI::ShowCandidateNumbers(BOOL* pfShow) {
  if (pfShow) *pfShow = TRUE;
  CLog(L"[candui] ShowCandidateNumbers -> TRUE");
  return S_OK;
}

STDMETHODIMP CNysrfCandUI::FinalizeExactCompositionString() {
  CLog(L"[candui] FinalizeExactCompositionString comp=%s", m_comp.c_str());
  return S_OK;
}

// ---- 服务层调用 ----
void CNysrfCandUI::Update(ITfUIElementMgr* mgr, ITfDocumentMgr* dim,
                          const std::vector<std::wstring>& cands, UINT sel, UINT pageSize,
                          const std::wstring& comp) {
  m_cands = cands;
  m_sel = sel;
  m_comp = comp;
  if (pageSize) m_pageSize = pageSize;
  if (dim) {
    dim->AddRef();
    if (m_dim) m_dim->Release();
    m_dim = dim;
  }
  m_updated = TF_CLUIE_COUNT | TF_CLUIE_SELECTION | TF_CLUIE_STRING | TF_CLUIE_PAGEINDEX;
  if (!mgr) {
    CLog(L"[candui] Update but mgr=null");
    return;
  }
  if (!m_begun) {
    // 首次：向系统注册一个 UI 元素（id 可能是 0，用 m_begun 防重复注册）
    m_begun = true;
    BOOL vis = TRUE;
    HRESULT hr = mgr->BeginUIElement(this, &vis, &m_dwId);
    m_appDraws = SUCCEEDED(hr) && !vis;
    m_shown = TRUE;
    CLog(L"[candui] BeginUIElement hr=0x%08lx show=%d id=%lu appDraws=%d n=%u",
         (unsigned long)hr, (int)vis, (unsigned long)m_dwId, (int)m_appDraws,
         (unsigned)m_cands.size());
  }
  HRESULT hr2 = mgr->UpdateUIElement(m_dwId);
  CLog(L"[candui] UpdateUIElement id=%lu hr=0x%08lx n=%u sel=%u",
       (unsigned long)m_dwId, (unsigned long)hr2, (unsigned)m_cands.size(), sel);
}

void CNysrfCandUI::End(ITfUIElementMgr* mgr) {
  if (mgr && m_begun) {
    HRESULT hr = mgr->EndUIElement(m_dwId);
    CLog(L"[candui] EndUIElement id=%lu hr=0x%08lx", (unsigned long)m_dwId,
         (unsigned long)hr);
  }
  m_begun = false;
  m_dwId = 0;
  m_shown = FALSE;
  m_appDraws = false;
  m_cands.clear();
  m_sel = 0;
  m_comp.clear();
  if (m_dim) {
    m_dim->Release();
    m_dim = nullptr;
  }
}
