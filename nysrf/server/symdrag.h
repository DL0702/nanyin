// symdrag.h — 符号面板「拖到目标窗口」支持
//
// 做法：符号已经在剪贴板里（单击时写入 CF_UNICODETEXT），
// 这里用 OleGetClipboard 拿到系统的 IDataObject，再配一个最小的 IDropSource
// 调 DoDragDrop —— 不用自己实现 IDataObject，几十行就够。
#pragma once

#include <windows.h>
#include <ole2.h>

// 最小 IDropSource：拖出去时显示复制光标，源窗口保持不动
class NysrfDropSource : public IDropSource {
 public:
  NysrfDropSource() : m_ref(1) {}

  // IUnknown
  STDMETHODIMP QueryInterface(REFIID riid, void** ppv) override {
    if (!ppv) return E_POINTER;
    if (riid == IID_IUnknown || riid == IID_IDropSource) {
      *ppv = static_cast<IDropSource*>(this);
      AddRef();
      return S_OK;
    }
    *ppv = nullptr;
    return E_NOINTERFACE;
  }
  STDMETHODIMP_(ULONG) AddRef() override { return InterlockedIncrement(&m_ref); }
  STDMETHODIMP_(ULONG) Release() override {
    const ULONG n = InterlockedDecrement(&m_ref);
    if (n == 0) delete this;
    return n;
  }

  // IDropSource
  STDMETHODIMP QueryContinueDrag(BOOL escape, DWORD keyState) override {
    if (escape) return DRAGDROP_S_CANCEL;
    if (!(keyState & MK_LBUTTON)) return DRAGDROP_S_DROP;
    return S_OK;
  }
  STDMETHODIMP GiveFeedback(DWORD) override { return DRAGDROP_S_USEDEFAULTCURSORS; }

 private:
  LONG m_ref;
};

// 开始一次拖放；成功时返回 true（数据已由目标接收）
inline bool NysrfStartSymbolDrag(HWND owner) {
  IDataObject* data = nullptr;
  if (FAILED(OleGetClipboard(&data)) || !data) return false;
  NysrfDropSource* src = new NysrfDropSource();
  DWORD effect = DROPEFFECT_COPY;
  const HRESULT hr = DoDragDrop(data, src, DROPEFFECT_COPY, &effect);
  src->Release();
  data->Release();
  return hr == DRAGDROP_S_DROP;
}
