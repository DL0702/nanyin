#include "ime/search_fn.h"

#include <new>
#include <utility>

extern void NysrfDbgLog(const wchar_t* what);

namespace {

void SLog(const wchar_t* what) { NysrfDbgLog(what); }

class CCandString : public ITfCandidateString {
 public:
  CCandString(std::wstring s, ULONG i) : m_s(std::move(s)), m_i(i) {}

  STDMETHODIMP QueryInterface(REFIID riid, void** ppv) override {
    if (!ppv) return E_INVALIDARG;
    *ppv = nullptr;
    if (riid == IID_IUnknown || riid == IID_ITfCandidateString) {
      *ppv = static_cast<ITfCandidateString*>(this);
      AddRef();
      return S_OK;
    }
    return E_NOINTERFACE;
  }
  STDMETHODIMP_(ULONG) AddRef() override { return InterlockedIncrement(&m_ref); }
  STDMETHODIMP_(ULONG) Release() override {
    LONG c = InterlockedDecrement(&m_ref);
    if (!c) delete this;
    return c;
  }

  STDMETHODIMP GetString(BSTR* pbstr) override {
    if (!pbstr) return E_INVALIDARG;
    *pbstr = SysAllocString(m_s.c_str());
    return *pbstr ? S_OK : E_OUTOFMEMORY;
  }
  STDMETHODIMP GetIndex(ULONG* pnIndex) override {
    if (!pnIndex) return E_INVALIDARG;
    *pnIndex = m_i;
    return S_OK;
  }

 private:
  ~CCandString() = default;
  std::wstring m_s;
  ULONG m_i;
  LONG m_ref = 1;
};

class CCandList : public ITfCandidateList {
 public:
  explicit CCandList(std::vector<std::wstring> c) : m_c(std::move(c)) {}

  STDMETHODIMP QueryInterface(REFIID riid, void** ppv) override {
    if (!ppv) return E_INVALIDARG;
    *ppv = nullptr;
    if (riid == IID_IUnknown || riid == IID_ITfCandidateList) {
      *ppv = static_cast<ITfCandidateList*>(this);
      AddRef();
      return S_OK;
    }
    return E_NOINTERFACE;
  }
  STDMETHODIMP_(ULONG) AddRef() override { return InterlockedIncrement(&m_ref); }
  STDMETHODIMP_(ULONG) Release() override {
    LONG c = InterlockedDecrement(&m_ref);
    if (!c) delete this;
    return c;
  }

  STDMETHODIMP EnumCandidates(IEnumTfCandidates** ppEnum) override {
    if (ppEnum) *ppEnum = nullptr;
    return E_NOTIMPL;
  }
  STDMETHODIMP GetCandidate(ULONG nIndex, ITfCandidateString** ppCand) override {
    if (!ppCand) return E_INVALIDARG;
    *ppCand = nullptr;
    if (nIndex >= m_c.size()) return E_INVALIDARG;
    *ppCand = new (std::nothrow) CCandString(m_c[nIndex], nIndex);
    return *ppCand ? S_OK : E_OUTOFMEMORY;
  }
  STDMETHODIMP GetCandidateNum(ULONG* pnCnt) override {
    if (!pnCnt) return E_INVALIDARG;
    *pnCnt = (ULONG)m_c.size();
    return S_OK;
  }
  STDMETHODIMP SetResult(ULONG nIndex, TfCandidateResult imcr) override {
    (void)nIndex;
    (void)imcr;
    return S_OK;
  }

 private:
  ~CCandList() = default;
  std::vector<std::wstring> m_c;
  LONG m_ref = 1;
};

}  // namespace

CNysrfSearchProvider::CNysrfSearchProvider() {
  InitializeCriticalSection(&m_cs);
}

CNysrfSearchProvider::~CNysrfSearchProvider() {
  DeleteCriticalSection(&m_cs);
}

void CNysrfSearchProvider::SetCandidates(const std::vector<std::wstring>& cands) {
  EnterCriticalSection(&m_cs);
  m_cands = cands;
  LeaveCriticalSection(&m_cs);
}

STDMETHODIMP CNysrfSearchProvider::QueryInterface(REFIID riid, void** ppv) {
  if (!ppv) return E_INVALIDARG;
  *ppv = nullptr;
  if (riid == IID_IUnknown || riid == IID_ITfFunctionProvider) {
    // 由 CNysrfService 提供 ITfFunctionProvider；本对象只作为 GetFunction 的返回值
    return E_NOINTERFACE;
  }
  if (riid == IID_ITfFnSearchCandidateProvider || riid == IID_ITfFunction) {
    *ppv = static_cast<ITfFnSearchCandidateProvider*>(this);
    AddRef();
    return S_OK;
  }
  return E_NOINTERFACE;
}

STDMETHODIMP_(ULONG) CNysrfSearchProvider::AddRef() {
  return InterlockedIncrement(&m_ref);
}

STDMETHODIMP_(ULONG) CNysrfSearchProvider::Release() {
  LONG c = InterlockedDecrement(&m_ref);
  if (!c) delete this;
  return c;
}

STDMETHODIMP CNysrfSearchProvider::GetDisplayName(BSTR* pbstrName) {
  if (!pbstrName) return E_INVALIDARG;
  *pbstrName = SysAllocString(L"nysrf 拼音输入法");
  return *pbstrName ? S_OK : E_OUTOFMEMORY;
}

STDMETHODIMP CNysrfSearchProvider::GetSearchCandidates(BSTR bstrQuery,
                                                       BSTR bstrApplicationId,
                                                       ITfCandidateList** pplist) {
  if (!pplist) return E_INVALIDARG;
  *pplist = nullptr;
  std::vector<std::wstring> copy;
  EnterCriticalSection(&m_cs);
  copy = m_cands;
  LeaveCriticalSection(&m_cs);

  wchar_t msg[192];
  wsprintfW(msg, L"[searchfn] GetSearchCandidates query=%s app=%s cached=%u",
            bstrQuery ? bstrQuery : L"(null)",
            bstrApplicationId ? bstrApplicationId : L"(null)", (unsigned)copy.size());
  SLog(msg);

  *pplist = new (std::nothrow) CCandList(std::move(copy));
  return *pplist ? S_OK : E_OUTOFMEMORY;
}

STDMETHODIMP CNysrfSearchProvider::SetResult(BSTR bstrQuery, BSTR bstrApplicationID,
                                             BSTR bstrResult) {
  wchar_t msg[192];
  wsprintfW(msg, L"[searchfn] SetResult query=%s app=%s result=%s",
            bstrQuery ? bstrQuery : L"(null)",
            bstrApplicationID ? bstrApplicationID : L"(null)",
            bstrResult ? bstrResult : L"(null)");
  SLog(msg);
  return S_OK;
}
