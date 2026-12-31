#pragma once
#include <msctf.h>
#include <functional>
#include "common/ipc.h"
#include "ime/pipe_client.h"

// 在 pic 上同步申请编辑会话并执行 fn；返回会话执行 HRESULT（申请失败返回失败码）
bool RunEditSession(ITfContext* pic, TfClientId tid, DWORD flags,
                    const std::function<HRESULT(TfEditCookie)>& fn, HRESULT* hrOut);

class CDispAttrInfo : public ITfDisplayAttributeInfo {
public:
  // IUnknown
  STDMETHODIMP QueryInterface(REFIID riid, void** ppv) override;
  STDMETHODIMP_(ULONG) AddRef() override;
  STDMETHODIMP_(ULONG) Release() override;
  // ITfDisplayAttributeInfo
  STDMETHODIMP GetGUID(GUID* pguid) override;
  STDMETHODIMP GetDescription(BSTR* pbstrDesc) override;
  STDMETHODIMP GetAttributeInfo(TF_DISPLAYATTRIBUTE* pAttr) override;
  STDMETHODIMP SetAttributeInfo(const TF_DISPLAYATTRIBUTE* pAttr) override;
  STDMETHODIMP Reset() override;

private:
  LONG m_ref = 1;
};

#include "ime/cand_ui.h"
#include "ime/search_fn.h"

class CNysrfService :
    public ITfTextInputProcessorEx,
    public ITfFunctionProvider,
    public ITfKeyEventSink,
    public ITfThreadMgrEventSink,
    public ITfThreadFocusSink,
    public ITfTextEditSink,
    public ITfCompartmentEventSink,
    public ITfCompositionSink,
    public ITfDisplayAttributeProvider {
public:
  CNysrfService() = default;
  ~CNysrfService() {
    if (m_searchFn) { m_searchFn->Release(); m_searchFn = nullptr; }
    if (m_candui) { m_candui->Release(); m_candui = nullptr; }
  }

  // IUnknown
  STDMETHODIMP QueryInterface(REFIID riid, void** ppv) override;
  STDMETHODIMP_(ULONG) AddRef() override;
  STDMETHODIMP_(ULONG) Release() override;

  // ITfTextInputProcessor
  STDMETHODIMP Activate(ITfThreadMgr* ptim, TfClientId tid) override;
  STDMETHODIMP Deactivate() override;

  // ITfTextInputProcessorEx
  STDMETHODIMP ActivateEx(ITfThreadMgr* ptim, TfClientId tid, DWORD dwFlags) override;

  // ITfFunctionProvider（搜索集成：把 ITfFnSearchCandidateProvider 提供给搜索框）
  STDMETHODIMP GetType(GUID* pguid) override;
  STDMETHODIMP GetDescription(BSTR* pbstrDesc) override;
  STDMETHODIMP GetFunction(REFGUID rguid, REFIID riid, IUnknown** ppunk) override;

  // ITfKeyEventSink
  STDMETHODIMP OnSetFocus(BOOL fForeground) override;
  STDMETHODIMP OnTestKeyDown(ITfContext* pic, WPARAM wParam, LPARAM lParam, BOOL* pfEaten) override;
  STDMETHODIMP OnKeyDown(ITfContext* pic, WPARAM wParam, LPARAM lParam, BOOL* pfEaten) override;
  STDMETHODIMP OnTestKeyUp(ITfContext* pic, WPARAM wParam, LPARAM lParam, BOOL* pfEaten) override;
  STDMETHODIMP OnKeyUp(ITfContext* pic, WPARAM wParam, LPARAM lParam, BOOL* pfEaten) override;
  STDMETHODIMP OnPreservedKey(ITfContext* pic, REFGUID rguid, BOOL* pfEaten) override;

  // ITfThreadMgrEventSink
  STDMETHODIMP OnInitDocumentMgr(ITfDocumentMgr* pdim) override;
  STDMETHODIMP OnUninitDocumentMgr(ITfDocumentMgr* pdim) override;
  STDMETHODIMP OnSetFocus(ITfDocumentMgr* pdimFocus, ITfDocumentMgr* pdimPrevFocus) override;
  STDMETHODIMP OnPushContext(ITfContext* pic) override;
  STDMETHODIMP OnPopContext(ITfContext* pic) override;

  // ITfThreadFocusSink
  STDMETHODIMP OnSetThreadFocus() override;
  STDMETHODIMP OnKillThreadFocus() override;

  // ITfTextEditSink
  STDMETHODIMP OnEndEdit(ITfContext* pic, TfEditCookie ecReadOnly, ITfEditRecord* pEditRecord) override;

  // ITfCompartmentEventSink
  STDMETHODIMP OnChange(REFGUID rguid) override;

  // ITfCompositionSink
  STDMETHODIMP OnCompositionTerminated(TfEditCookie ecWrite, ITfComposition* pComposition) override;

  // ITfDisplayAttributeProvider
  STDMETHODIMP EnumDisplayAttributeInfo(IEnumTfDisplayAttributeInfo** ppEnum) override;
  STDMETHODIMP GetDisplayAttributeInfo(REFGUID guidInfo, ITfDisplayAttributeInfo** ppInfo) override;

private:
  bool GetCaretRect(ITfContext* pic, RECT* rc);
  bool ApplyReply(ITfContext* pic, const NysrfResp& r);
  bool AskEngine(ITfContext* pic, UINT vk, LPARAM lParam, BYTE down, NysrfResp* resp);
  // 控制台/终端窗口：这类宿主的 TSF 组合会被吃掉却不结束，所以走"提交式"通道
  bool IsConsoleHost(ITfContext* pic);
  bool IsCoreWindowHost(ITfContext* pic);
  // 分段上屏：一次 edit session 内完成「上屏 text + 用 rest 开启新组合」。
  // 分成两次 session 会在微信这类宿主上被拒，导致剩余拼音丢失。
  bool CommitAndRestartComp(ITfContext* pic, const wchar_t* text, const wchar_t* rest);
  bool CommitText(ITfContext* pic, const wchar_t* text);
  // 控制台专用：只做纯文本插入，不建组合（conhost 对纯插入可靠，对组合不可靠）
  bool CommitTextPlain(ITfContext* pic, const wchar_t* text);
  bool SetOrStartComp(ITfContext* pic, const wchar_t* text);
  bool ClearComposition(ITfContext* pic);
  void CancelByApp();
  void SendToPipe(DWORD type, ITfContext* pic, UINT vk, UINT scan, BYTE down);
  // 上报"本输入法当前是否在被使用"，状态窗据此显示/隐藏。**只在状态变化时**才发，
  // 因为 Activate/Deactivate 与 OnSetFocus/OnKillThreadFocus 会重复触发同一件事。
  void ReportActive(bool on);
  HRESULT SetKeyboardOpen(bool open);
  void AdviseTextEditSink(ITfDocumentMgr* pdim);
  void UnadviseTextEditSink();

  LONG m_ref = 1;
  ITfThreadMgr* m_tim = nullptr;
  TfClientId m_tid = 0;
  ITfComposition* m_comp = nullptr;
  ITfDocumentMgr* m_lastDoc = nullptr;
  // 系统候选窗（ITfCandidateListUIElement）：由系统在宿主自己的 UI 里渲染，
  // 这样才能在开始菜单等 CoreWindow 界面上显示候选（搜狗也是这么做的）
  CNysrfCandUI* m_candui = nullptr;
  ITfUIElementMgr* m_uielemMgr = nullptr;
  DWORD m_sinkCookie = TF_INVALID_COOKIE;
  DWORD m_tfFocusCookie = TF_INVALID_COOKIE;
  DWORD m_compSinkCookie = TF_INVALID_COOKIE;
  DWORD m_teSinkCookie = TF_INVALID_COOKIE;
  ITfContext* m_teCtx = nullptr;   // TextEditSink 已挂接的上下文
  ITfCompartment* m_kbComp = nullptr; // 键盘开合 compartment（持引用以便退订）
  // 搜索集成（ITfFunctionProvider + ITfFnSearchCandidateProvider）
  CNysrfSearchProvider* m_searchFn = nullptr;
  bool m_funcRegistered = false;
  bool m_eng = false;
  // 是否正在组合（最近一次引擎回复的 composing）。
  // 提交式通道（WPS）没有 ITfComposition，只能靠它判断：
  //   · 组合中 -> Enter/空格/Esc/方向键是输入法的键，OnTestKeyDown 要回 TRUE
  //   · 非组合 -> 这些键必须回 FALSE 直接交还给应用
  //               （回了 TRUE 再在 OnKeyDown 回 FALSE，TSF 并不把键还给应用 ->
  //                用户实测 WPS 文字里 Enter 完全没反应）
  bool m_compActive = false;
  // 按键通道是否已注册：Deactivate 不再注销，靠它防止重复 Advise
  bool m_keySinkAdvised = false;
  bool m_shiftPending = false;
  bool m_activeReported = false; // 已上报的激活状态（去重用）
  // 本键是否经过了 OnTestKeyDown。真实 conhost **从不调用** OnTestKeyDown
  // （实测：按键直接进 OnKeyDown，日志里连 [host] 都没有），而 TSF 感知的宿主会调。
  // 用它区分"真控制台"（走提交式，不建组合）与"普通 TSF 宿主"（走正常组合）——
  // 否则测试程序/被包装的控制台会被误判，把正常组合也变成提交式。
  bool m_testKeyDownSeen = false;
  // OnTestKeyDown 问过引擎后把回答缓存下来给 OnKeyDown 用 —— 不能问两次，
  // 那会让引擎把同一个键处理两遍（敲一个字母上屏两个）。
  bool m_haveResp = false;
  UINT m_respVk = 0;
  bool m_respShift = false, m_respCtrl = false, m_respAlt = false;
  NysrfResp m_resp{};
  NysrfPipeClient m_pipe;
};
