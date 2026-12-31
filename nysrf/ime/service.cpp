#include "ime/service.h"
#include "common/nysrf_guids.h"
#include <cstdio>
#include <new>
#include <vector>
#include <string>
#include <msctf.h>
#include "ime/coretext_bridge.h"

// debug log：多路径回退。AppContainer（开始菜单搜索等）写不了 %TEMP%，
// 所以先写 C:\ProgramData\nysrf\ime.log（安装时已授 Everyone 写权限），再退 %TEMP%。
#include <atomic>

static int g_capsTracked = -1;  // -1 未知 / 0 关 / 1 开
static inline bool vik_is_caps(UINT v) { return v == VK_CAPITAL; }

// TSF 是否已激活过（后备键盘通道据此决定是否接管）
std::atomic<bool> g_tsfActivated{false};

// 调试日志开关：默认关闭。
// 为什么改成默认关：原来每次按键都会写一行（[test]/[down]/[key]/[comp]/[candui]），
// 一天能涨到 24MB，而这是**按键热路径上的同步文件写入**，
// 在 Word/WPS 这类频繁重绘的宿主里会放大卡顿与闪烁。
// 需要排查时：设环境变量 NYSRF_LOG=1，或建文件 C:\\ProgramData\\nysrf\\enable-log。
static bool NysrfLogEnabled() {
  static int s = -1;
  if (s < 0) {
    s = 0;
    wchar_t v[8] = {0};
    if (GetEnvironmentVariableW(L"NYSRF_LOG", v, 8) > 0 && v[0] == L'1') s = 1;
    else if (GetFileAttributesW(L"C:\\ProgramData\\nysrf\\enable-log") != INVALID_FILE_ATTRIBUTES) s = 1;
  }
  return s == 1;
}

void NysrfDbgLog(const wchar_t* what) {
  if (!NysrfLogEnabled()) return;
  static FILE* g_f = nullptr;
  static bool g_tried = false;
  static std::wstring g_path;

  if (!g_tried) {
    g_tried = true;
    const wchar_t* kCandidates[] = {
        L"C:\\ProgramData\\nysrf\\ime.log",
    };
    for (const wchar_t* p : kCandidates) {
      FILE* f = _wfopen(p, L"ab");
      if (f) {
        g_f = f;
        g_path = p;
        break;
      }
    }
    if (!g_f) {
      wchar_t tmp[MAX_PATH];
      if (GetTempPathW(MAX_PATH, tmp)) {
        std::wstring p = std::wstring(tmp) + L"nysrf-ime.log";
        FILE* f = _wfopen(p.c_str(), L"ab");
        if (f) {
          g_f = f;
          g_path = p;
        }
      }
    }
  }
  if (!g_f) return;
  SYSTEMTIME st;
  GetLocalTime(&st);
  fwprintf(g_f, L"[%02u:%02u:%02u.%03u][pid=%lu] %s\n", st.wHour, st.wMinute, st.wSecond,
           st.wMilliseconds, GetCurrentProcessId(), what);
  fflush(g_f);
}

#ifndef TF_INVALID_COOKIE
#define TF_INVALID_COOKIE ((DWORD)-1)
#endif

namespace {

class CEditSessionImpl : public ITfEditSession {
public:
  explicit CEditSessionImpl(std::function<HRESULT(TfEditCookie)> fn) : m_fn(std::move(fn)) {}
  STDMETHODIMP QueryInterface(REFIID riid, void** ppv) override {
    if (!ppv) return E_INVALIDARG;
    if (riid == IID_IUnknown || riid == IID_ITfEditSession) { *ppv = static_cast<ITfEditSession*>(this); AddRef(); return S_OK; }
    *ppv = nullptr; return E_NOINTERFACE;
  }
  STDMETHODIMP_(ULONG) AddRef() override { return InterlockedIncrement(&m_ref); }
  STDMETHODIMP_(ULONG) Release() override {
    LONG c = InterlockedDecrement(&m_ref);
    if (!c) delete this;
    return c;
  }
  STDMETHODIMP DoEditSession(TfEditCookie ec) override { return m_fn(ec); }

private:
  std::function<HRESULT(TfEditCookie)> m_fn;
  LONG m_ref = 1;
};

HRESULT SetDisplayAttr(ITfContext* pic, TfEditCookie ec, ITfRange* range) {
  ITfCategoryMgr* cat = nullptr;
  HRESULT hr = CoCreateInstance(CLSID_TF_CategoryMgr, nullptr, CLSCTX_INPROC_SERVER,
                                IID_ITfCategoryMgr, (void**)&cat);
  if (FAILED(hr)) return hr;
  TfGuidAtom atom = 0;
  hr = cat->RegisterGUID(GUID_NYSRF_DISPLAY_ATTR, &atom);
  cat->Release();
  if (FAILED(hr)) return hr;
  ITfProperty* prop = nullptr;
  hr = pic->GetProperty(GUID_PROP_ATTRIBUTE, &prop);
  if (FAILED(hr)) return hr;
  VARIANT v;
  VariantInit(&v);
  v.vt = VT_I4;
  v.lVal = atom;
  hr = prop->SetValue(ec, range, &v);
  prop->Release();
  return hr;
}

} // namespace

bool RunEditSession(ITfContext* pic, TfClientId tid, DWORD flags,
                    const std::function<HRESULT(TfEditCookie)>& fn, HRESULT* hrOut) {
  CEditSessionImpl* ses = new CEditSessionImpl(fn);
  HRESULT hrSession = E_FAIL;
  HRESULT hr = pic->RequestEditSession(tid, ses, flags, &hrSession);
  ses->Release();
  if (hrOut) *hrOut = SUCCEEDED(hr) ? hrSession : hr;
  return SUCCEEDED(hr) && SUCCEEDED(hrSession);
}

// 同步优先、失败回退异步。
// Word/Excel 这类宿主会间歇性（有时是每个键都）拒绝 TF_ES_SYNC 编辑会话
// （TS_E_SYNCHRONOUS），以前一被拒就整体失败 -> OnKeyDown 复位组合 + 不吞键
// -> 候选窗每键收起重开（闪烁）+ 字母漏进文档（"没法用"）。
// 被拒的同步请求对文档没有副作用（回调没跑过），用 TF_ES_ASYNC 重试同一份回调；
// 异步会话在应用 UI 线程的下一次派发前执行（TSF 按请求顺序串行化），
// 人工打字（两次按键 >= 数十 ms）时状态机不会乱序。
bool RunEditSessionFlex(ITfContext* pic, TfClientId tid, DWORD rw,
                        const std::function<HRESULT(TfEditCookie)>& fn, HRESULT* hrOut) {
  HRESULT hr = E_FAIL;
  if (RunEditSession(pic, tid, TF_ES_SYNC | rw, fn, &hr)) return true;
  if (hrOut) *hrOut = hr;
  static LONG s_asyncLogged = 0;
  if (InterlockedIncrement(&s_asyncLogged) <= 30) {
    wchar_t b[96];
    wsprintfW(b, L"[edit] 同步编辑会话被拒 (hr=%08lX) -> 回退 TF_ES_ASYNC", (unsigned long)hr);
    NysrfDbgLog(b);
  }
  HRESULT hr2 = E_FAIL;
  const bool ok = RunEditSession(pic, tid, TF_ES_ASYNC | rw, fn, &hr2);
  if (hrOut) *hrOut = hr2;
  return ok;
}

// ---- IUnknown ----

STDMETHODIMP CNysrfService::QueryInterface(REFIID riid, void** ppv) {
  if (!ppv) return E_INVALIDARG;
  *ppv = nullptr;
  if (riid == IID_IUnknown)
    *ppv = static_cast<IUnknown*>(static_cast<ITfTextInputProcessor*>(this));
  else if (riid == IID_ITfTextInputProcessor) *ppv = static_cast<ITfTextInputProcessor*>(this);
  else if (riid == IID_ITfTextInputProcessorEx) *ppv = static_cast<ITfTextInputProcessorEx*>(this);
  else if (riid == IID_ITfFunctionProvider) *ppv = static_cast<ITfFunctionProvider*>(this);
  else if (riid == IID_ITfKeyEventSink) *ppv = static_cast<ITfKeyEventSink*>(this);
  else if (riid == IID_ITfThreadMgrEventSink) *ppv = static_cast<ITfThreadMgrEventSink*>(this);
  else if (riid == IID_ITfThreadFocusSink) *ppv = static_cast<ITfThreadFocusSink*>(this);
  else if (riid == IID_ITfTextEditSink) *ppv = static_cast<ITfTextEditSink*>(this);
  else if (riid == IID_ITfCompartmentEventSink) *ppv = static_cast<ITfCompartmentEventSink*>(this);
  else if (riid == IID_ITfCompositionSink) *ppv = static_cast<ITfCompositionSink*>(this);
  else if (riid == IID_ITfDisplayAttributeProvider) *ppv = static_cast<ITfDisplayAttributeProvider*>(this);
  if (!*ppv) return E_NOINTERFACE;
  AddRef();
  return S_OK;
}

STDMETHODIMP_(ULONG) CNysrfService::AddRef() { return InterlockedIncrement(&m_ref); }

STDMETHODIMP_(ULONG) CNysrfService::Release() {
  LONG c = InterlockedDecrement(&m_ref);
  if (!c) delete this;
  return c;
}

// ---- 激活 / 停用 ----

STDMETHODIMP CNysrfService::Activate(ITfThreadMgr* ptim, TfClientId tid) {
  if (!ptim) return E_INVALIDARG;
  Deactivate();
  m_tim = ptim;
  m_tim->AddRef();
  m_tid = tid;

  // ---- 搜索集成：把 ITfFunctionProvider 注册给 TSF ----
  // 开始菜单搜索框靠 GetFunctionProvider(CLSID) + ITfFnSearchCandidateProvider
  // 判断这个 IME 是否「搜索兼容」；不注册就永远拿不到内联候选（只能自己画浮窗，
  // 而桌面浮窗盖不过开始菜单的 CoreWindow）。
  if (!m_searchFn) m_searchFn = new (std::nothrow) CNysrfSearchProvider();
  {
    ITfSourceSingle* ss = nullptr;
    if (SUCCEEDED(m_tim->QueryInterface(IID_ITfSourceSingle, (void**)&ss)) && ss) {
      HRESULT hr = ss->AdviseSingleSink(m_tid, IID_ITfFunctionProvider,
                                        static_cast<ITfFunctionProvider*>(this));
      m_funcRegistered = SUCCEEDED(hr);
      wchar_t b[96];
      wsprintfW(b, L"[fnprov] AdviseSingleSink hr=0x%08lx", (unsigned long)hr);
      NysrfDbgLog(b);
      ss->Release();
    } else {
      NysrfDbgLog(L"[fnprov] no ITfSourceSingle");
    }
  }

  // 自愈：输入法被激活时若引擎（nysrf_server.exe）不在，顺手把它拉起来。
  // 传 0 表示只发起启动、不等待，避免拖慢激活；等用户真正开始打字时它已经在跑。
  // 引擎若中途崩了，按键路径里的 NysrfPipeClient::Ensure() 还会再兜一次。
  NysrfEnsureServer(0);

  ITfKeystrokeMgr* km = nullptr;
  if (SUCCEEDED(m_tim->QueryInterface(IID_ITfKeystrokeMgr, (void**)&km))) {
    // fForeground=TRUE 是传统应用（CUAS）按键交付的关键；FALSE 只在完整 TSF 应用收键
    // 【每次 Activate 都重新挂 KeyEventSink】
    // 2026-12-23 用户实测：Win+Space 切到别的输入法再切回 nysrf，微信里就再也
    // 打不了字。日志显示切回时只有 ActivateEx、没有 [keysink] Advise：
    // TSF 在 Deactivate→ActivateEx 时清掉了 KeyEventSink 订阅，但我们的
    // m_keySinkAdvised 还是 true（Deactivate 为了 WPS 丢 Activate 的情况故意没
    // Unadvise），于是 if (!m_keySinkAdvised) 直接跳过，按键永久进不来。
    // 现在每次 Activate 都 Unadvise(旧 tid)+Advise(新 tid)，幂等，不依赖旧标志。
    HRESULT hrSink = km->UnadviseKeyEventSink(m_tid);
    HRESULT hrAdv = km->AdviseKeyEventSink(m_tid, (ITfKeyEventSink*)this, TRUE);
    m_keySinkAdvised = SUCCEEDED(hrAdv);
    {
      wchar_t ks[128];
      wsprintfW(ks, L"[keysink] re-Advise hr=0x%08lx (unadv=0x%08lx)", (unsigned long)hrAdv, (unsigned long)hrSink);
      NysrfDbgLog(ks);
    }
    km->Release();
  }
  ITfSource* src = nullptr;
  if (SUCCEEDED(m_tim->QueryInterface(IID_ITfSource, (void**)&src))) {
    src->AdviseSink(IID_ITfThreadMgrEventSink, (ITfThreadMgrEventSink*)this, &m_sinkCookie);
    // 线程焦点监听（Weasel 同款）：焦点进线程时重申键盘开合
    src->AdviseSink(IID_ITfThreadFocusSink, (ITfThreadFocusSink*)this, &m_tfFocusCookie);
    src->Release();
  }
  SetKeyboardOpen(true);
  // 键盘开合 compartment 变更监听：被系统关闭时立即重申打开
  {
    ITfCompartmentMgr* cm = nullptr;
    if (SUCCEEDED(m_tim->QueryInterface(IID_ITfCompartmentMgr, (void**)&cm))) {
      if (SUCCEEDED(cm->GetCompartment(GUID_COMPARTMENT_KEYBOARD_OPENCLOSE, &m_kbComp))) {
        ITfSource* csrc = nullptr;
        if (SUCCEEDED(m_kbComp->QueryInterface(IID_ITfSource, (void**)&csrc))) {
          csrc->AdviseSink(IID_ITfCompartmentEventSink, (ITfCompartmentEventSink*)this,
                           &m_compSinkCookie);
          csrc->Release();
        }
      }
      cm->Release();
    }
  }
  // 告诉 server"本输入法被激活了"：状态窗只在激活期间显示，
  // 否则它会一直挂在屏幕上（用户切走别的输入法后还在）。
  ReportActive(true);
  return S_OK;
}

STDMETHODIMP CNysrfService::ActivateEx(ITfThreadMgr* ptim, TfClientId tid, DWORD dwFlags) {
  g_tsfActivated.store(true);
  // 系统候选窗：把候选交给系统渲染（CoreWindow 宿主只有这条路能显示候选）
  if (!m_candui) m_candui = new (std::nothrow) CNysrfCandUI();
  if (!m_uielemMgr && ptim) {
    HRESULT hr = ptim->QueryInterface(IID_ITfUIElementMgr, (void**)&m_uielemMgr);
    wchar_t b[128];
    wsprintfW(b, L"[uielem] QI ITfUIElementMgr hr=0x%08lx mgr=%p",
              (unsigned long)hr, (void*)m_uielemMgr);
    NysrfDbgLog(b);
  }
  wchar_t msg[96];
  wsprintfW(msg, L"ActivateEx flags=%08lx", dwFlags);
  NysrfDbgLog(msg);
  return Activate(ptim, tid);
}

// ---- ITfFunctionProvider（搜索集成）----
STDMETHODIMP CNysrfService::GetType(GUID* pguid) {
  if (!pguid) return E_INVALIDARG;
  *pguid = CLSID_NYSRF_TEXT_SERVICE;
  return S_OK;
}

STDMETHODIMP CNysrfService::GetDescription(BSTR* pbstrDesc) {
  if (!pbstrDesc) return E_INVALIDARG;
  *pbstrDesc = SysAllocString(L"nysrf 拼音输入法");
  return *pbstrDesc ? S_OK : E_OUTOFMEMORY;
}

STDMETHODIMP CNysrfService::GetFunction(REFGUID rguid, REFIID riid, IUnknown** ppunk) {
  if (!ppunk) return E_INVALIDARG;
  *ppunk = nullptr;
  wchar_t b[192];
  wsprintfW(b, L"[fnprov] GetFunction riid=%08lx-%04x-%04x rguid=%08lx",
            (unsigned long)riid.Data1, (unsigned)riid.Data2, (unsigned)riid.Data3,
            (unsigned long)rguid.Data1);
  NysrfDbgLog(b);
  if (riid == IID_ITfFnSearchCandidateProvider || riid == IID_ITfFunction) {
    if (!m_searchFn) m_searchFn = new (std::nothrow) CNysrfSearchProvider();
    if (!m_searchFn) return E_OUTOFMEMORY;
    *ppunk = static_cast<ITfFnSearchCandidateProvider*>(m_searchFn);
    m_searchFn->AddRef();
    NysrfDbgLog(L"[fnprov] GetFunction -> search candidate provider");
    return S_OK;
  }
  return E_NOINTERFACE;
}

STDMETHODIMP CNysrfService::OnSetThreadFocus() {
  NysrfDbgLog(L"OnSetThreadFocus");
  SetKeyboardOpen(true);
  ReportActive(true); // 本线程拿到前台焦点：可能正在用本输入法
  return S_OK;
}

STDMETHODIMP CNysrfService::OnKillThreadFocus() {
  NysrfDbgLog(L"OnKillThreadFocus");
  // 【关键】焦点离开本线程时也要隐藏状态窗。TSF 在这种情况**不一定**调 Deactivate，
  // 只靠 Deactivate 会出现"切到别的程序后，那个 中/半/。/≡ 还挂在屏幕上"。
  ReportActive(false);
  return S_OK;
}

STDMETHODIMP CNysrfService::OnEndEdit(ITfContext*, TfEditCookie, ITfEditRecord*) {
  static bool logged = false;
  if (!logged) {
    logged = true;
    NysrfDbgLog(L"OnTextEditChange first");
  }
  return S_OK;
}

STDMETHODIMP CNysrfService::OnChange(REFGUID rguid) {
  if (rguid != GUID_COMPARTMENT_KEYBOARD_OPENCLOSE || !m_kbComp) return S_OK;
  // 只在值变为 0（被外部关闭）时重申打开；SetValue 本身会再触发 OnChange，
  // 无条件重开会递归
  VARIANT v;
  VariantInit(&v);
  if (SUCCEEDED(m_kbComp->GetValue(&v)) && v.vt == VT_I4 && v.lVal == 0) {
    SetKeyboardOpen(true);
    NysrfDbgLog(L"compartment closed -> reopen");
  }
  VariantClear(&v);
  return S_OK;
}

STDMETHODIMP CNysrfService::Deactivate() {
  if (!m_tim) return S_OK;
  ReportActive(false); // 取消激活 -> 状态窗隐藏
  if (m_comp) {
    ClearComposition(nullptr);
    SendToPipe(NYSRF_REQ_CANCEL, nullptr, 0, 0, 0);
  }
  if (m_lastDoc) { m_lastDoc->Release(); m_lastDoc = nullptr; }
  SetKeyboardOpen(false);
  // 【按键通道：只在开始菜单(CoreWindow)宿主里注销】
  //
  // 历史：
  //   · 早期为了对抗「豆包/润工作抢焦点导致打不出中文」，这里不注销 ——
  //     结果开始菜单搜索框（CoreWindow 宿主）里候选窗彻底不出现（用户实测），所以恢复注销。
  //   · 但 2026-11 用户反馈「WPS 里打字打着打着就没反应，窗口还在、WPS 也响应，
  //     只是任何键都进不来」—— 实测卡死瞬间：引擎 CPU 0%、WPS Responding=True，
  //     说明 DLL 压根没被调用 = 按键订阅丢了。
  //     WPS 是 Qt 应用，会高频 Activate/Deactivate，某次只收到 Deactivate 没收到
  //     Activate 时，订阅就永久丢失，用户体感就是「卡死」。
  //
  // 折中：用 GetForegroundWindow 的窗口类名判断宿主类型。
  //   · CoreWindow（开始菜单/搜索框）→ 仍然注销（那里必须靠候选窗自带 owner 才能显示）
  //   · 其它普通应用（WPS/Rwork/记事本…）→ 保留订阅，这样即使宿主吞掉一次 Activate，
  //     按键仍然能进来，最坏情况是组合态没清干净，但绝不会「敲什么都没反应」。
  bool coreWindowHost = false;
  {
    HWND fg = GetForegroundWindow();
    if (fg) {
      wchar_t cls[160] = L"";
      if (GetClassNameW(fg, cls, 160) &&
          (wcsstr(cls, L"Windows.UI.Core.CoreWindow") || wcsstr(cls, L"ApplicationFrameWindow"))) {
        coreWindowHost = true;
      }
    }
  }
  if (coreWindowHost) {
    ITfKeystrokeMgr* km = nullptr;
    if (SUCCEEDED(m_tim->QueryInterface(IID_ITfKeystrokeMgr, (void**)&km))) {
      km->UnadviseKeyEventSink(m_tid);
      km->Release();
    }
    m_keySinkAdvised = false;
  }
  if (m_sinkCookie != TF_INVALID_COOKIE) {
    ITfSource* src = nullptr;
    if (SUCCEEDED(m_tim->QueryInterface(IID_ITfSource, (void**)&src))) {
      src->UnadviseSink(m_sinkCookie);
      src->Release();
    }
    m_sinkCookie = TF_INVALID_COOKIE;
  }
  if (m_tfFocusCookie != TF_INVALID_COOKIE) {
    ITfSource* src = nullptr;
    if (SUCCEEDED(m_tim->QueryInterface(IID_ITfSource, (void**)&src))) {
      src->UnadviseSink(m_tfFocusCookie);
      src->Release();
    }
    m_tfFocusCookie = TF_INVALID_COOKIE;
  }
  if (m_kbComp && m_compSinkCookie != TF_INVALID_COOKIE) {
    ITfSource* csrc = nullptr;
    if (SUCCEEDED(m_kbComp->QueryInterface(IID_ITfSource, (void**)&csrc))) {
      csrc->UnadviseSink(m_compSinkCookie);
      csrc->Release();
    }
  }
  if (m_kbComp) { m_kbComp->Release(); m_kbComp = nullptr; }
  m_compSinkCookie = TF_INVALID_COOKIE;
  if (m_funcRegistered) {
    ITfSourceSingle* ss = nullptr;
    if (SUCCEEDED(m_tim->QueryInterface(IID_ITfSourceSingle, (void**)&ss)) && ss) {
      ss->UnadviseSingleSink(m_tid, IID_ITfFunctionProvider);
      ss->Release();
    }
    m_funcRegistered = false;
  }
  UnadviseTextEditSink();
  m_tim->Release();
  m_tim = nullptr;
  m_tid = 0;
  return S_OK;
}

HRESULT CNysrfService::SetKeyboardOpen(bool open) {
  ITfCompartmentMgr* cm = nullptr;
  if (FAILED(m_tim->QueryInterface(IID_ITfCompartmentMgr, (void**)&cm))) return E_FAIL;
  ITfCompartment* comp = nullptr;
  HRESULT hr = cm->GetCompartment(GUID_COMPARTMENT_KEYBOARD_OPENCLOSE, &comp);
  if (SUCCEEDED(hr)) {
    VARIANT v;
    VariantInit(&v);
    v.vt = VT_I4; // GUID_COMPARTMENT_KEYBOARD_OPENCLOSE 只接受 VT_I4；VT_BOOL 会 E_INVALIDARG
    v.lVal = open ? 1 : 0;
    hr = comp->SetValue(m_tid, &v);
    comp->Release();
  }
  cm->Release();
  return hr;
}

// ---- ITfKeyEventSink ----

STDMETHODIMP CNysrfService::OnSetFocus(BOOL fForeground) {
  if (!fForeground && m_comp) CancelByApp();
  // 前台/非前台同样要反映到状态窗：切到别的程序就收起来，切回来再显示
  ReportActive(fForeground != FALSE);
  return S_OK;
}

// 上报激活状态（去重：Activate/Deactivate 与 OnSetFocus/OnKillThreadFocus 会重复触发）
void CNysrfService::ReportActive(bool on) {
  if (m_activeReported == on) return;
  m_activeReported = on;
  SendToPipe(NYSRF_REQ_ACTIVE, nullptr, on ? 1 : 0, 0, 0);
}

// 控制台/终端窗口判定。
//
// 为什么需要：conhost 会把 TSF 组合里的文字**当真实输入吃掉**，却不结束组合 ——
// 于是文档里留下了首字符，而最后提交时又把整串写一遍：cmd 里敲 ipconfig
// 实际得到 iipconfig（实测复现，日志显示全程无失败、组合也从未被终止，
// 所以 OnCompositionTerminated 里的引擎复位救不了它）。
// 这类窗口交给 IMM32 通道（nysrf.ime）去做；TSF 这边一律直通，
// 至少保证 ASCII 输入是正确的。代价是控制台里用 TSF 打不了中文。
bool CNysrfService::IsConsoleHost(ITfContext* pic) {
  HWND cands[3] = {};
  if (pic) {
    ITfContextView* view = nullptr;
    if (SUCCEEDED(pic->GetActiveView(&view)) && view) {
      view->GetWnd(&cands[0]);
      view->Release();
    }
  }
  // 光看 context 的 view 窗口不够：控制台里它往往是个隐藏的 TSF 宿主窗口，
  // 类名不是 ConsoleWindowClass。补上"本线程焦点窗口"作为第二个来源。
  // **不要**用 GetForegroundWindow()：它可能是**别的进程**的控制台
  // （实测把 e2e_tsf 测试程序误判成控制台，走了提交式通道导致 edit2="nihao "）。
  cands[1] = GetFocus();
  static HWND s_logged = nullptr;
  for (HWND w : cands) {
    if (!w) continue;
    wchar_t cls[128] = {};
    if (!GetClassNameW(w, cls, 127)) continue;
    if (w != s_logged) { // 每个窗口只记一次，便于事后判断为什么没识别出来
      s_logged = w;
      wchar_t b[192];
      wsprintfW(b, L"[host] wnd=%p class=%s", w, cls);
      NysrfDbgLog(b);
    }
    if (!_wcsicmp(cls, L"ConsoleWindowClass") ||
        !_wcsicmp(cls, L"CASCADIA_HOSTING_WINDOW_CLASS"))
      return true;
  }
  return false;
}

// CoreText/CoreWindow 宿主（开始菜单搜索、设置等 UWP 界面）：
// 它们能接受 SetText 但不渲染组合态，所以也要走"提交式"通道。
bool CNysrfService::IsCoreWindowHost(ITfContext* pic) {
  HWND h = GetFocus();
  if (!h) return false;
  wchar_t cls[128] = L"";
  if (!GetClassNameW(h, cls, 128)) return false;
  if (wcsstr(cls, L"Windows.UI.Core.CoreWindow")) return true;
  // 有些宿主焦点在内层控件上，向上找几层
  HWND top = GetAncestor(h, GA_ROOT);
  if (top && top != h && GetClassNameW(top, cls, 128)) {
    if (wcsstr(cls, L"Windows.UI.Core.CoreWindow")) return true;
  }
  return false;
}

// 把一次按键交给引擎，拿回它的处理意见。down=1 按下 / 0 抬起。
bool CNysrfService::AskEngine(ITfContext* pic, UINT vk, LPARAM lParam, BYTE down,
                              NysrfResp* resp) {
  if (!m_tim) return false;
  NysrfKeyReq req{};
  req.vkey = vk;
  req.scan = (lParam >> 16) & 0xFF;
  req.down = down;
  // bit1 = Caps Lock：引擎据此把字母键直接上屏大写（不进拼音组合）
  // Caps Lock 判定：三来源合并。
  // 单靠 GetKeyState 不够：Chromium 类宿主（微信/Electron）里 TIP 回调线程
  // 不一定是持有键盘焦点的那个，GetKeyState 可能读到 0。
  //   ① GetKeyState      —— 线程级，经典 Win32 有效
  //   ② g_capsTracked    —— 自己跟踪 VK_CAPITAL 翻转（最可靠）
  //   ③ GetAsyncKeyState —— 兼容用（低位文档说不保证）
  {
    const SHORT gks = GetKeyState(VK_CAPITAL);
    if (vik_is_caps(vk) && down) g_capsTracked = (g_capsTracked == 1) ? 0 : 1;
    if ((gks & 1) != 0) g_capsTracked = 1;
    const bool capsOn = ((gks & 1) != 0) || (g_capsTracked == 1) ||
                        ((GetAsyncKeyState(VK_CAPITAL) & 1) != 0);
    if (down && capsOn) req.down |= 2;
  }
  req.shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
  req.ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
  req.alt = (GetKeyState(VK_MENU) & 0x8000) != 0;
  // scan 低 8 位是扫描码，高位空闲：bit8 = caret 有效。
  // 取不到可靠光标时必须如实告诉 server —— 以前失败会发 {0,0,0,0}，
  // server 照着把候选窗摆到屏幕左上角，下次成功又跳回来（打字闪烁）。
  if (pic && GetCaretRect(pic, &req.caret)) req.scan |= 0x100;
  return m_pipe.Request(NYSRF_REQ_KEY, req, resp);
}


// 【测试专用】环境变量 NYSRF_FORCE_WPS=1 时，强制把当前宿主当作 WPS 处理。
// 目的：让 e2e_tsf.exe 这类标准 TSF 宿主也能走到 WPS 专用的
//       「提交式通道 + 四级回退提交」分支，从而在不需要真人操作 WPS 的情况下
//       验证那条分支是否真的能把中文写进文档。
// 生产环境下这个变量不会被设置，行为与之前完全一致。
static bool ForceWpsForTest() {
  static int s_v = -1;
  if (s_v < 0) {
    wchar_t buf[8] = L"";
    s_v = (GetEnvironmentVariableW(L"NYSRF_FORCE_WPS", buf, 8) > 0 && buf[0] == L'1') ? 1 : 0;
  }
  return s_v == 1;
}

STDMETHODIMP CNysrfService::OnTestKeyDown(ITfContext* pic, WPARAM wParam, LPARAM lParam, BOOL* pfEaten) {
  *pfEaten = FALSE;
  {
    wchar_t m[96];
    wsprintfW(m, L"[test] vk=%u", (unsigned)wParam);
    NysrfDbgLog(m);
  }
  m_haveResp = false;
  if (!m_tim || !pic) return S_OK;
  const bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
  const bool alt = (GetKeyState(VK_MENU) & 0x8000) != 0;
  if (ctrl || alt) return S_OK; // 组合键一律直通

  // 【WPS 提交式通道：TestKeyDown 不问引擎】
  // 实测（2026-11-25）：WPS 里打 dianzi，候选窗显示成 ddiiaannzzii —— 每个字母翻倍。
  // 原因是 OnTestKeyDown 和 OnKeyDown **各往引擎送了一次键**：
  //   TestKeyDown 问一次（引擎把字母吃进组合串）
  //   OnKeyDown   又走提交式通道问一次（引擎再吃一次）
  // 所以提交式宿主必须在 TestKeyDown 里**不问引擎**，只回一声"这个键我要"，交给 OnKeyDown 唯一处理。
  {
    HWND fg = GetForegroundWindow();
    wchar_t cls[160] = L"";
    bool commitStyleHost = false;
    if (fg && GetClassNameW(fg, cls, 160))
      commitStyleHost = (wcscmp(cls, L"XLMAIN") == 0 || wcscmp(cls, L"OpusApp") == 0) || ForceWpsForTest();
    if (commitStyleHost) {
      m_testKeyDownSeen = true;
      // 【提交式通道：一律先问引擎，再把同一份回答缓存给 OnKeyDown 复用】
      //
      // 历史教训（2026-11 ~ 12 月多次踩坑）：
      //  · 以前 Test 阶段凭「键名分类」直接回 TRUE/FALSE，不问引擎。
      //  · 但引擎的 eat 并不是由键名唯一决定的：
      //      - 中文空闲时按数字 0-9：引擎回 eat=FALSE（不归输入法），旧代码把它们
      //        当"标点"回 TRUE -> TSF 记账 -> 数字消失。
      //      - 组合中按方向键/Home/End：中文模式引擎吃（翻页）；英文联想模式引擎
      //        回 passThrough（提交字母、键交还应用）；旧代码不看引擎一律 TRUE ->
      //        英文联想时方向键消失。
      //      - 英文模式且关闭英文联想时，字母引擎回 FALSE -> 旧代码仍回 TRUE -> 字母消失。
      //      - 非组合时 Enter/Space/Esc 引擎回 eat=FALSE -> 旧代码回 TRUE -> 键消失。
      //  · 正确做法与普通宿主一致：Test 阶段问一次引擎，按**引擎的 eat** 回；
      //    把回答缓存给 OnKeyDown 复用（绝不问两次，否则一个字母上屏两个）。
      //  · 引擎要求 passThrough（先提交、键还给应用）时，也必须在 Test 阶段提交，
      //    这样返回 FALSE 时应用才能收到这个键。
      NysrfResp resp{};
      if (!AskEngine(pic, (UINT)wParam, lParam, 1, &resp)) {
        *pfEaten = FALSE;   // 引擎不在：直通
        return S_OK;
      }
      if ((UINT)wParam == VK_SHIFT) {
        wchar_t dbg[80];
        wsprintfW(dbg, L"[shift] test-down eat=%d eng=%d", resp.eat ? 1 : 0, resp.english ? 1 : 0);
        NysrfDbgLog(dbg);
      }
      const bool shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
      if (resp.passThrough) {
        // 先提交已组合内容，再把键放给应用；不能让 OnKeyDown 重复提交
        if (resp.commit[0]) CommitTextPlain(pic, resp.commit);
        m_eng = (resp.english != 0);
        m_compActive = (resp.composing != 0);
        m_haveResp = false;
        *pfEaten = FALSE;
        return S_OK;
      }
      m_resp = resp;
      m_respVk = (UINT)wParam;
      m_respShift = shift;
      m_respCtrl = ctrl;
      m_respAlt = alt;
      m_haveResp = (resp.eat != 0);   // 只在要接管时缓存给 OnKeyDown
      m_eng = (resp.english != 0);
      m_compActive = (resp.composing != 0);
      *pfEaten = resp.eat ? TRUE : FALSE;
      return S_OK;
    }
  }

  // 控制台：只记下"本键走过 TestKeyDown"，不在这里改变处理方式。
  // 真 conhost 根本不会调这个回调（所以标志保持 false，OnKeyDown 才走提交式）；
  // TSF 感知的宿主（含测试程序）会调，标志为 true，OnKeyDown 仍走正常组合。
  m_testKeyDownSeen = IsConsoleHost(pic);

  NysrfResp resp{};
  if (!AskEngine(pic, (UINT)wParam, lParam, 1, &resp)) {
    // Shift 独击切中/英靠这两条链路；server 不在时静默直通会表现得像"Shift 失灵"，
    // 留一行日志能立刻分辨"键没到 TIP"还是"键到了但引擎不在"。
    if ((UINT)wParam == VK_SHIFT) NysrfDbgLog(L"[shift] test-down ask-fail(引擎不在)");
    return S_OK; // server 没跑：直通
  }
  if ((UINT)wParam == VK_SHIFT) {
    wchar_t dbg[80];
    wsprintfW(dbg, L"[shift] test-down eat=%d comp=%d", resp.eat ? 1 : 0, resp.composing ? 1 : 0);
    NysrfDbgLog(dbg);
  }
  m_resp = resp;
  m_respVk = (UINT)wParam;
  m_respShift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
  m_respCtrl = ctrl;
  m_respAlt = alt;
  m_haveResp = true;

  if (resp.passThrough) {
    // 引擎要求"把已输入的组合上屏，然后把这个键原样放给应用"。
    // 必须**在这个阶段**上屏并声明不接管：TSF 里 OnTestKeyDown 一旦说了接管，
    // 之后 OnKeyDown 再改口 FALSE 也不会把键还给应用 —— 标点就丢了。
    m_haveResp = false; // 别让 OnKeyDown 复用这条回复（会重复上屏一次）
    if (!ApplyReply(pic, resp)) {
      *pfEaten = TRUE; // 上屏没成功：先接管，交给 OnKeyDown 再试一次（宁可少个标点也别丢字）
      return S_OK;
    }
    *pfEaten = FALSE;
    return S_OK;
  }

  // 【关键】只有引擎说"这个键我处理"才声明接管。
  // 原来这里是无条件 TRUE（只要有输入法就全接管），而 OnKeyDown 里引擎说
  // "不管"时又改口 FALSE —— 但那个键已经要不回来了：表现为**未组合时
  // Backspace / Delete / 方向键 / 数字 全部失效**（用户实测：资源管理器改文件名时按 Delete 没反应）。
  *pfEaten = resp.eat ? TRUE : FALSE;
  return S_OK;
}

STDMETHODIMP CNysrfService::OnTestKeyUp(ITfContext* pic, WPARAM wParam, LPARAM lParam, BOOL* pfEaten) {
  *pfEaten = FALSE;
  if (!m_tim || !pic) return S_OK;
  NysrfResp resp{};
  if (!AskEngine(pic, (UINT)wParam, lParam, 0, &resp)) {
    if ((UINT)wParam == VK_SHIFT) NysrfDbgLog(L"[shift] test-up ask-fail(引擎不在)");
    return S_OK;
  }
  if ((UINT)wParam == VK_SHIFT) {
    wchar_t dbg[80];
    wsprintfW(dbg, L"[shift] test-up eat=%d eng=%d", resp.eat ? 1 : 0, resp.english ? 1 : 0);
    NysrfDbgLog(dbg);
  }
  if (resp.commit[0]) {
    // 【组合中 Shift 独击 -> 当前拼音当英文上屏】引擎在 shift-up 的回复里给了
    // commit（raw 字母）+ english=1 + composing=0。必须在 Test 阶段就上屏：
    // 之后这个抬起键会被交还应用（或不再回调 TIP），没有别的地方会应用这条回复。
    bool isWps = false;
    {
      HWND fg = GetForegroundWindow();
      wchar_t cls[160] = L"";
      if (fg && GetClassNameW(fg, cls, 160))
        isWps = (wcscmp(cls, L"XLMAIN") == 0 || wcscmp(cls, L"OpusApp") == 0) || ForceWpsForTest();
    }
    bool ok;
    if (isWps) ok = CommitTextPlain(pic, resp.commit);
    else ok = ApplyReply(pic, resp);
    if (!ok) NysrfDbgLog(L"[shift] composing-up commit Apply/Commit failed");
    m_eng = resp.english;
    m_compActive = (resp.composing != 0);
    *pfEaten = FALSE;
    return S_OK;
  }
  m_eng = resp.english;
  *pfEaten = resp.eat ? TRUE : FALSE; // 同样别一律接管（Shift 独击切模式仍会被接管）
  return S_OK;
}

STDMETHODIMP CNysrfService::OnKeyDown(ITfContext* pic, WPARAM wParam, LPARAM lParam, BOOL* pfEaten) {
  // 【黑匣子】用户报「WPS 里打着打着就没反应，窗口还在、WPS 也响应」。
  // 这种情况最可能是按键订阅丢失（DLL 压根没被调用），但自动化测不出来。
  // 这里放一个极轻量的心跳：每 30 秒写一行到 heartbeat.txt，
  // 内容是「累计收到多少次按键 + 订阅状态 + 当前焦点窗口类名」。
  // 下次卡死时看这个文件的两个时间点就能判定：
  //   · 卡死后按键计数还在涨  -> DLL 有被调用，问题在引擎/管道
  //   · 卡死后按键计数不涨    -> 订阅丢了，问题在 TSF 激活
  // 30 秒一行，写盘开销可以忽略（对比之前每键一行 51MB 的 owner.log）。
  {
    static LONG s_keyCount = 0;
    static DWORD s_lastBeat = 0;
    InterlockedIncrement(&s_keyCount);
    const DWORD now = GetTickCount();
    // 5 秒一次（原来 30 秒）：卡死后 5 秒内就能看出按键计数有没有继续增长。
    // 写盘量仍可忽略：每 5 秒一行 ≈ 12 行/分钟，一天不到 1MB。
    if (s_lastBeat == 0 || now - s_lastBeat > 5000) {
      s_lastBeat = now;
      FILE* hb = _wfopen(L"C:\\ProgramData\\nysrf\\heartbeat.txt", L"ab");
      if (hb) {
        HWND fg = GetForegroundWindow();
        wchar_t cls[160] = L"";
        if (fg) GetClassNameW(fg, cls, 160);
        fwprintf(hb, L"[%lu] keys=%ld advised=%d fg=%p cls=%s\n",
                 (unsigned long)now, (long)s_keyCount, m_keySinkAdvised ? 1 : 0,
                 (void*)fg, cls);
        fclose(hb);
      }
    }
  }
  *pfEaten = FALSE;
  if (!m_tim || !pic) return S_OK;
  UINT vk = (UINT)wParam;
  bool shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
  bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
  bool alt = (GetKeyState(VK_MENU) & 0x8000) != 0;

  if (m_lastDoc) m_lastDoc->Release();
  pic->GetDocumentMgr(&m_lastDoc);

  if (ctrl || alt) {
    if (m_comp) {
      ClearComposition(pic);
      SendToPipe(NYSRF_REQ_CANCEL, nullptr, 0, 0, 0);
    }
    return S_OK; // 组合键一律直通
  }
  // 控制台/终端：conhost 不调 OnTestKeyDown、直接调这里，而且它会把 TSF 组合里的文字
  // 当真实输入吃掉却不结束组合（cmd 里 ipconfig 变 iipconfig）。
  // 所以控制台走**提交式**通道：
  //   * 完全不建组合（不 StartComposition / 不 SetText）—— conhost 对纯文本插入可靠，
  //     刚才那个 iipconfig 正说明"插入是通的、组合才是坏的"；
  //   * 字母由我们吞掉，拼音与候选**只显示在 nysrf_server 画的候选窗**里
  //     （服务端自己绘制，不依赖文档里的组合态）；
  //   * 用户选中后，用纯 InsertTextAtSelection 一次性把中文插进命令行。
  // 这样就不需要 IMM32 通道了（nysrf.ime 那条路被系统的静态校验挡着，见提交记录）。
  // conhost：没走过 TestKeyDown 的控制台；CoreWindow：CoreText 宿主（搜索框等）
  // 两者都要走"提交式"通道：不建组合，只在候选窗显示，选中后一次性插入。
  //
  // 【WPS 也走提交式】黑匣子实测（2026-11-25）：WPS 表格（XLMAIN）/ WPS 文字（OpusApp）
  // 里**每个进程只收到 1 次 OnKeyDown**，之后 TSF 完全停止投递（heartbeat 的 keys 永远是 1），
  // 而 advised=1、WPS Responding=True、引擎 CPU 0% —— 不是卡死、不是性能，是按键订阅失效。
  // 第一下按键正好是我们第一次 StartComposition 的那一下：WPS 接下组合后
  // 我们的 SetText 失败、组合卡住，键盘就被 WPS 自己接管了，再也不回调我们。
  // 所以 WPS 这类 Qt/CUAS 应用不建组合更稳 —— 走提交式通道：
  //   · 字母由我们吞掉，拼音和候选只显示在 nysrf_server 画的候选窗里
  //   · 选中后用 InsertTextAtSelection 一次性插入
  // 这样根本不碰组合，也就没有"组合卡住"这条路。
  bool wpsHost = false;
  {
    HWND fg = GetForegroundWindow();
    if (fg) {
      wchar_t cls[160] = L"";
      if (GetClassNameW(fg, cls, 160))
        wpsHost = (wcscmp(cls, L"XLMAIN") == 0 || wcscmp(cls, L"OpusApp") == 0) || ForceWpsForTest();
    }
  }
  const bool consoleOnly =
      (IsConsoleHost(pic) && !m_testKeyDownSeen) || wpsHost;
  m_testKeyDownSeen = false;
  if (consoleOnly) {
    NysrfResp cresp{};
    bool haveResp = false;
    if (m_haveResp && m_respVk == vk && m_respShift == shift &&
        m_respCtrl == ctrl && m_respAlt == alt) {
      cresp = m_resp;   // TestKeyDown 已经问过引擎：复用，绝不问第二次
      m_haveResp = false;
      haveResp = true;
    }
    if (!haveResp) {
      // 回退：宿主没调 OnTestKeyDown（真 conhost 就是这样）。保守分类：
      //   · 字母：吞（进入组合）
      //   · 组合中：空格/回车/Esc/方向/翻页/Home/End 归输入法；数字 1-9 选候选
      //   · 中文模式（非英文）：OEM 标点、Shift+数字 归输入法（出全角标点）
      //   · 其它：放行
      const bool isLetter = (vk >= 'A' && vk <= 'Z');
      const bool isImeKey = m_compActive &&
          (vk == VK_SPACE || vk == VK_RETURN || vk == VK_ESCAPE ||
           vk == VK_LEFT || vk == VK_RIGHT || vk == VK_UP || vk == VK_DOWN ||
           vk == VK_PRIOR || vk == VK_NEXT || vk == VK_HOME || vk == VK_END);
      const bool isDigit = (vk >= '0' && vk <= '9');
      const bool isOemPunct = (vk >= VK_OEM_1 && vk <= VK_OEM_3) ||
                              (vk >= VK_OEM_4 && vk <= VK_OEM_7) ||
                              (vk == VK_OEM_COMMA) || (vk == VK_OEM_PERIOD) ||
                              (vk == VK_OEM_MINUS) || (vk == VK_OEM_PLUS);
      // 数字：组合中 1-9 = 选候选（中文/英文联想都支持）；
      //       中文模式 Shift+数字 = ！＠＃…；其它情况还给应用（空闲时按数字要能打数字）
      const bool digitUsable = isDigit && (
          (!shift && m_compActive && vk >= '1' && vk <= '9') ||
          (shift && !m_eng));
      const bool punctUsable = (isOemPunct && !m_eng);
      // 【console 的 Shift 也要进引擎】conhost 不调 OnTestKeyDown，只在 OnKeyDown
      // 走这套白名单。原来 VK_SHIFT 不属于任何一类 → 直接放行给控制台，引擎永远收不到
      // Shift 独击，表现为「PowerShell/cmd 里一直是中文模式，Shift 切不了英文」。
      // 让 Shift 走 AskEngine 的 down 路径：引擎记录 shiftPendingAt，300ms 定时器
      // （NysrfShiftTimerTick，Chromium 同款）确认独击后切中英；组合中则按 2.1.89
      // 逻辑把当前 raw 当英文上屏并切英文。Shift+字母 会被引擎当作组合（不会误切）。
      const bool shiftKey = (vk == VK_SHIFT);
      if (!isLetter && !isImeKey && !punctUsable && !digitUsable && !shiftKey) {
        *pfEaten = FALSE;
        return S_OK;
      }
      if (!AskEngine(pic, vk, lParam, 1, &cresp)) return S_OK; // server 不在：直通
    }
    m_compActive = (cresp.composing != 0);
    m_eng = (cresp.english != 0);
    if (cresp.commit[0]) CommitTextPlain(pic, cresp.commit); // 只上屏，不建组合
    *pfEaten = cresp.eat ? TRUE : FALSE;
    return S_OK;
  }

  NysrfResp resp{};
  if (m_haveResp && m_respVk == vk && m_respShift == shift && m_respCtrl == ctrl &&
      m_respAlt == alt) {
    resp = m_resp; // 复用 OnTestKeyDown 问到的结果：绝不能问两次，否则引擎处理两遍
    m_haveResp = false;
  } else if (!AskEngine(pic, vk, lParam, 1, &resp)) {
    return S_OK; // server 未运行：直通
  }
  {
    wchar_t dbg[192];
    wsprintfW(dbg, L"[key] vk=%02X eat=%d comp=%d commit=%d eng=%d pt=%d", vk, resp.eat,
              resp.composing, resp.commit[0] ? 1 : 0, resp.english, resp.passThrough);
    NysrfDbgLog(dbg);
  }
  if (resp.passThrough) {
    // 英文模式收尾：先把已输入的文本提交掉，再把这个键原样放给应用。
    // （不能走下面那条路：那条只在"吞键"时才 ApplyReply。）
    ApplyReply(pic, resp);
    *pfEaten = FALSE;
    return S_OK;
  }
  *pfEaten = resp.eat;
  m_compActive = (resp.composing != 0);
  if (*pfEaten && !ApplyReply(pic, resp)) {
    // 引擎说"这个键我处理"，但我们没能把组合串/上屏文本写进文档
    // （Chromium 等应用的文本存储会拒绝 InsertTextAtSelection / StartComposition）。
    // 此时绝对不能吞键：否则用户按下的键凭空消失，连英文字母都出不来。
    *pfEaten = FALSE;
    SendToPipe(NYSRF_REQ_CANCEL, pic, 0, 0, 0); // 复位引擎组合态，避免与文档错位
    NysrfDbgLog(L"[key] ApplyReply 失败 -> 不吞键并复位组合（候选窗会闪一下就是这个）");
  }
  return S_OK;
}

STDMETHODIMP CNysrfService::OnKeyUp(ITfContext* pic, WPARAM wParam, LPARAM lParam, BOOL* pfEaten) {
  // 【对齐 TSF 的标准做法（搜狗等亦如此）】keydown 和 keyup 是**独立**两次决策：
  //   · keydown：该吞就吞（组合中的字母/选词键），不该吞就放行；
  //   · keyup  ：只在**确实处于组合态**时吞，其余一律放行。
  //
  // 之前这里无条件 TRUE，把所有按键的抬起都吃掉了。很多网页（ERP 的 SN 搜索框、
  // onkeyup="if(e.code==='Enter') doSearch()"）监听的是**抬起**，被吞就永远收不到
  // 回车 —— 用户实测同一页面搜狗能回车搜索、我们不能。
  //
  // 注意：上一次把「放行抬起」和「Deactivate 不注销按键通道」一起改了，开始菜单
  // 坏掉的是后者。现在 Deactivate 已恢复注销，这里可以单独放行抬起。
  UNREFERENCED_PARAMETER(pic);
  UNREFERENCED_PARAMETER(lParam);
  UNREFERENCED_PARAMETER(wParam);
  *pfEaten = (m_comp != nullptr) ? TRUE : FALSE;
  return S_OK;
}

STDMETHODIMP CNysrfService::OnPreservedKey(ITfContext* pic, REFGUID rguid, BOOL* pfEaten) {
  UNREFERENCED_PARAMETER(pic); UNREFERENCED_PARAMETER(rguid);
  *pfEaten = FALSE;
  return S_OK;
}

// ---- ITfThreadMgrEventSink ----

STDMETHODIMP CNysrfService::OnInitDocumentMgr(ITfDocumentMgr*) { return S_OK; }
STDMETHODIMP CNysrfService::OnUninitDocumentMgr(ITfDocumentMgr*) { return S_OK; }
STDMETHODIMP CNysrfService::OnPushContext(ITfContext*) { return S_OK; }
STDMETHODIMP CNysrfService::OnPopContext(ITfContext*) { return S_OK; }

STDMETHODIMP CNysrfService::OnSetFocus(ITfDocumentMgr* pdimFocus, ITfDocumentMgr* pdimPrevFocus) {
  // 焦点文档变更时挂接文本编辑监听（对齐 Weasel 行为）
  AdviseTextEditSink(pdimFocus);
  if (m_comp && pdimPrevFocus && m_lastDoc == pdimPrevFocus) CancelByApp();

  // 【已回退】这里原来会在 OnSetFocus 里对宿主强制 Unadvise+Advise 重建按键订阅。
  // 它修好了 WPS 的「一个键之后就没反应」，但把润工作（Electron）弄卡死了 ——
  // 2026-11-27 用户实测。之后再怎么按宿主类型分流都没能两边同时成立。
  //
  // 结论：这个重建本身是危险操作（在焦点回调里摘挂全局输入法订阅），
  // 不能在没搞清楚 TSF 状态机的情况下继续放进去。
  // 现在恢复成"什么都不做"——即润工作能用的那个版本。WPS 的订阅问题另行处理。
  return S_OK;
}

// ---- ITfCompositionSink ----

STDMETHODIMP CNysrfService::OnCompositionTerminated(TfEditCookie ecWrite, ITfComposition* pComposition) {
  if (m_comp && (!pComposition || pComposition == m_comp)) {
    NysrfDbgLog(L"[comp] 应用终止了组合 -> 复位引擎（否则下一个键会把整串重插一遍）");
    ITfRange* range = nullptr;
    if (SUCCEEDED(m_comp->GetRange(&range)) && range) {
      range->SetText(ecWrite, 0, L"", 0);
      range->Release();
    }
    m_comp->EndComposition(ecWrite);
    m_comp->Release();
    m_comp = nullptr;
    // 必须复位引擎。有些应用（典型是控制台 cmd/conhost）会把组合里的文字当普通输入
    // **吃掉并随即结束组合**：文档里已经留下了那些字母，而引擎里还留着完整的组合串。
    // 若不复位，下一个键 SetOrStartComp() 走"无组合"分支会把**整串**再插一遍 ——
    // 敲 ipconfig 会变成 iipconfig（实测就是这个）。
    // 复位后每个字母各走一遍，cmd 里得到正确的 ipconfig。
    // 注：微信不需要靠这条（实测日志里它从不终止组合）；微信那个"闪一下"是服务端
    // "按键抬起也刷新候选窗"造成的，已在 pipe_server.cpp 里单独修掉。
    SendToPipe(NYSRF_REQ_CANCEL, nullptr, 0, 0, 0);
  }
  return S_OK;
}

// ---- ITfDisplayAttributeProvider ----

STDMETHODIMP CNysrfService::EnumDisplayAttributeInfo(IEnumTfDisplayAttributeInfo** ppEnum) {
  *ppEnum = nullptr;
  return E_NOTIMPL;
}

STDMETHODIMP CNysrfService::GetDisplayAttributeInfo(REFGUID guidInfo, ITfDisplayAttributeInfo** ppInfo) {
  if (!ppInfo) return E_INVALIDARG;
  *ppInfo = nullptr;
  if (guidInfo != GUID_NYSRF_DISPLAY_ATTR) return E_INVALIDARG;
  *ppInfo = new CDispAttrInfo();
  return S_OK;
}

STDMETHODIMP CDispAttrInfo::QueryInterface(REFIID riid, void** ppv) {
  if (!ppv) return E_INVALIDARG;
  if (riid == IID_IUnknown || riid == IID_ITfDisplayAttributeInfo) {
    *ppv = static_cast<ITfDisplayAttributeInfo*>(this);
    AddRef();
    return S_OK;
  }
  *ppv = nullptr;
  return E_NOINTERFACE;
}
STDMETHODIMP_(ULONG) CDispAttrInfo::AddRef() { return InterlockedIncrement(&m_ref); }
STDMETHODIMP_(ULONG) CDispAttrInfo::Release() {
  LONG c = InterlockedDecrement(&m_ref);
  if (!c) delete this;
  return c;
}
STDMETHODIMP CDispAttrInfo::GetGUID(GUID* pguid) { *pguid = GUID_NYSRF_DISPLAY_ATTR; return S_OK; }
STDMETHODIMP CDispAttrInfo::GetDescription(BSTR* pbstr) {
  *pbstr = SysAllocString(L"nysrf 组合串");
  return *pbstr ? S_OK : E_OUTOFMEMORY;
}
STDMETHODIMP CDispAttrInfo::GetAttributeInfo(TF_DISPLAYATTRIBUTE* pAttr) {
  ZeroMemory(pAttr, sizeof(*pAttr));
  pAttr->crText.type = TF_CT_NONE;
  pAttr->crBk.type = TF_CT_NONE;
  pAttr->crLine.type = TF_CT_COLORREF;
  pAttr->crLine.cr = RGB(14, 159, 110);
  pAttr->lsStyle = TF_LS_SOLID;
  pAttr->fBoldLine = TRUE;
  pAttr->bAttr = TF_ATTR_INPUT;
  return S_OK;
}
STDMETHODIMP CDispAttrInfo::SetAttributeInfo(const TF_DISPLAYATTRIBUTE*) { return E_NOTIMPL; }
STDMETHODIMP CDispAttrInfo::Reset() { return E_NOTIMPL; }

// ---- 组合与会话 ----

bool CNysrfService::GetCaretRect(ITfContext* pic, RECT* rc) {
  ZeroMemory(rc, sizeof(*rc));
  if (!pic) return false;
  bool ok = false;
  HRESULT hr;
  RunEditSession(pic, m_tid, TF_ES_SYNC | TF_ES_READ,
                 [&](TfEditCookie ec) -> HRESULT {
                   ITfContextView* view = nullptr;
                   HRESULT hr2 = pic->GetActiveView(&view);
                   if (FAILED(hr2) || !view) return E_FAIL;
                   ITfRange* range = nullptr;
                   if (m_comp) {
                     m_comp->GetRange(&range);
                     if (range) {
                       ITfRange* at = nullptr;
                       if (SUCCEEDED(range->Clone(&at)) && at) {
                         at->Collapse(ec, TF_ANCHOR_START);
                         range->Release();
                         range = at;
                       }
                     }
                   } else {
                     TF_SELECTION sel{};
                     ULONG fetched = 0;
                     if (SUCCEEDED(pic->GetSelection(ec, TF_DEFAULT_SELECTION, 1, &sel, &fetched)) && fetched)
                       range = sel.range;
                   }
                   if (range) {
                     BOOL clipped = FALSE;
                     if (SUCCEEDED(view->GetTextExt(ec, range, rc, &clipped))) ok = true;
                     range->Release();
                   }
                   view->Release();
                   return S_OK;
                 },
                 &hr);
  // ---- 合理性检查 + 兜底 ----
  // GetTextExt 在部分宿主里会失败（同步请求被拒 -> rc 保持 {0,0,0,0}）或给出
  // 不可靠坐标。零矩形/离谱矩形以前会被当成"合理"直接发给 server，候选窗就
  // 被摆到屏幕左上角；下一次键成功又跳回光标处 —— 表现就是"打字时候选窗
  // 一闪一闪"（Word/Excel 这类宿主最容易触发）。现在：失败如实返回 false，
  // 由调用方在请求里标记 caret 无效，server 就不会移动候选窗。
  {
    const int w = rc->right - rc->left;
    const int h = rc->bottom - rc->top;
    const bool zeroRect = (rc->left == 0 && rc->top == 0 && w == 0 && h == 0);
    const bool sane = !zeroRect && (rc->left > -8000 && rc->left < 20000 &&
                                    rc->top > -8000 && rc->top < 20000 && h >= 0 &&
                                    h < 400 && w >= 0 && w < 4000);
    if (!ok || (!sane && !IsCoreWindowHost(pic))) {
      // 非搜索框宿主：GetTextExt 失败或坐标离谱 -> 试 Win32 系统插入符。
      // 注意以前这里 GUITHREADINFO 救回来之后还会被下面搜索框定位块无条件
      // 覆盖掉（候选窗被摆到搜索框位置），普通应用里同样表现为乱跳。
      GUITHREADINFO gti{};
      gti.cbSize = sizeof(gti);
      HWND fg = GetForegroundWindow();
      DWORD fgTid = fg ? GetWindowThreadProcessId(fg, nullptr) : 0;
      if (fgTid && GetGUIThreadInfo(fgTid, &gti) && gti.hwndCaret) {
        POINT pt{gti.rcCaret.left, gti.rcCaret.bottom};
        ClientToScreen(gti.hwndCaret, &pt);
        rc->left = pt.x;
        rc->top = pt.y;
        rc->right = pt.x + 1;
        rc->bottom = pt.y + 24;
        ok = true;
        NysrfDbgLog(L"[caret] sync-fail/insane -> 系统插入符兜底");
        return ok;
      }
      if (ok) {
        // GetTextExt "成功"但坐标离谱且没有系统插入符：宁可不用，也别乱跳。
        NysrfDbgLog(L"[caret] insane 且无系统插入符 -> 放弃本次光标");
        ok = false;
      } else {
        static LONG s_failLogged = 0;
        if (InterlockedIncrement(&s_failLogged) <= 50)
          NysrfDbgLog(L"[caret] 同步编辑会话失败（TS_E_SYNCHRONOUS 等）-> caret 无效");
      }
      return ok;
    }
    if (IsCoreWindowHost(pic)) {
      // 按搜狗的位置：候选窗贴在搜索框正上方、左对齐。
      // 返回搜索框的左上角，引擎会把它放在这个点的上方（有越界翻转）。
      HWND fg = GetForegroundWindow();
      MONITORINFO mi{};
      mi.cbSize = sizeof(mi);
      HMONITOR mon = fg ? MonitorFromWindow(fg, MONITOR_DEFAULTTONEAREST) : nullptr;
      int L = 90, T = 1480;  // 默认：开始菜单搜索框大致位置
      if (mon && GetMonitorInfoW(mon, &mi)) {
        // 垂直：贴近搜索框那一行；水平：放在开始菜单面板右侧空闲区。
        // 面板占左侧约 1240px（我们画不到它内部，那是 CoreWindow 的视觉树），
        // 右侧 x>1300 是空的，候选窗放那里能完整显示。
        // UIAccess 已生效：候选窗可以直接压在开始菜单面板上，
        // 所以按搜狗的位置——面板内、搜索框正上方、左对齐。
        L = mi.rcWork.left + 90;
        T = mi.rcWork.bottom - 400;
        if (L < mi.rcWork.left + 100) L = mi.rcWork.left + 100;
      }
      rc->left = L;
      rc->top = T;
      rc->right = L + 1;
      rc->bottom = T + 24;
      return true;
    }
    // 正常路径：前 30 次记一条，观察各宿主真实的光标矩形（排查闪烁用，量大可关）
    static LONG s_okLogged = 0;
    if (InterlockedIncrement(&s_okLogged) <= 30) {
      wchar_t m[160];
      wsprintfW(m, L"[caret] ok (%ld,%ld)-(%ld,%ld) %ldx%ld", rc->left, rc->top, rc->right,
                rc->bottom, (long)w, (long)h);
      NysrfDbgLog(m);
    }
  }
  return ok;
}

bool CNysrfService::SetOrStartComp(ITfContext* pic, const wchar_t* text) {
  if (!pic) return false;
  // 闭包按值捕获：RunEditSessionFlex 的异步回退会在本函数返回之后才执行 lambda，
  // 按引用捕获的 pic/text 会悬空（2026-12-18 润工作崩溃）。
  const std::wstring textCopy = text ? text : L"";
  NysrfDbgLog(m_comp ? L"[comp] 更新已有组合" : L"[comp] 新建组合（上一个被应用终止了）");
  HRESULT hr;
  bool ok = RunEditSessionFlex(pic, m_tid, TF_ES_READWRITE,
                           [this, pic, textCopy](TfEditCookie ec) -> HRESULT {
                             HRESULT hr2 = S_OK;   // 无 m_comp 分支不会给它赋值，原代码读未初始化值（C4700）
                             if (m_comp) {
                               ITfRange* range = nullptr;
                               if (FAILED(m_comp->GetRange(&range)) || !range) return E_FAIL;
                               hr2 = range->SetText(ec, 0, textCopy.c_str(), -1);
                               range->Release();
                               return hr2;
                             }
                             ITfInsertAtSelection* ias = nullptr;
                             if (FAILED(pic->QueryInterface(IID_ITfInsertAtSelection, (void**)&ias))) return E_FAIL;
                             ITfRange* range = nullptr;
                             TF_SELECTION sel;
                               ULONG nsel = 0;
                               if (FAILED(pic->GetSelection(ec, TF_DEFAULT_SELECTION, 1, &sel, &nsel)) ||
                                   nsel == 0 || !sel.range) {
                                 ias->Release();
                                 NysrfDbgLog(L"[fail] SetOrStartComp: GetSelection");
                                 return E_FAIL;
                               }
                               range = sel.range;
                             ias->Release();
                             if (FAILED(hr2) || !range) return E_FAIL;
                             ITfContextComposition* cc = nullptr;
                             if (SUCCEEDED(pic->QueryInterface(IID_ITfContextComposition, (void**)&cc))) {
                               cc->StartComposition(ec, range, (ITfCompositionSink*)this, &m_comp);
                                 if (m_comp) range->SetText(ec, 0, textCopy.c_str(), -1);
                               cc->Release();
                             }
                             SetDisplayAttr(pic, ec, range);
                             range->Release();
                             return m_comp ? S_OK : E_FAIL;
                           },
                           &hr);
  if (!ok) {
    // 带上 HRESULT：区分"应用拒了同步会话"（TS_E_SYNCHRONOUS）和回调内部失败
    wchar_t b[96];
    wsprintfW(b, L"[fail] SetOrStartComp hr=%08lX", (unsigned long)hr);
    NysrfDbgLog(b);
  }
  return ok;
}

// 分段上屏专用：在**同一个 edit session** 里
//   ① 把 text 写进当前组合的 range（上屏）
//   ② EndComposition 结束旧组合
//   ③ 在光标的当前位置 StartComposition，写入 rest（剩余拼音继续组合）
// 为什么必须合并：拆成 CommitText + SetOrStartComp 是两次同步会话，
// 微信这类宿主在第一次结束后会拒绝第二次，剩余拼音直接消失（用户实测）。
// 分段上屏专用：在**同一个 edit session** 里完成
//   ① 上屏 text
//   ② 结束旧组合
//   ③ 把选区移到 text 之后，在**同一段 range 上**开新组合写 rest
// 全过程只开一次组合、只用一个 range，避免"新组合把刚上屏的字包进去"。
bool CNysrfService::CommitAndRestartComp(ITfContext* pic, const wchar_t* text,
                                         const wchar_t* rest) {
  if (!pic || !text) return false;
  // 同上：异步回退时 lambda 晚于本函数执行，按值捕获 + 拷贝字符串。
  const std::wstring textCopy = text;
  const std::wstring restCopy = rest ? rest : L"";
  HRESULT hr;
  bool ok = RunEditSessionFlex(pic, m_tid, TF_ES_READWRITE,
                               [this, pic, textCopy, restCopy](TfEditCookie ec) -> HRESULT {
    // ---- ① 上屏：优先写进现有组合；没有组合就插到选区 ----
    ITfRange* range = nullptr;
    if (m_comp) {
      m_comp->GetRange(&range);
    } else {
      ITfInsertAtSelection* ias = nullptr;
      if (FAILED(pic->QueryInterface(IID_ITfInsertAtSelection, (void**)&ias))) return E_FAIL;
      HRESULT h2 = ias->InsertTextAtSelection(ec, 0, textCopy.c_str(), -1, &range);
      ias->Release();
      if (FAILED(h2) || !range) return E_FAIL;
    }
    if (!range) return E_FAIL;
    HRESULT hrSet = range->SetText(ec, 0, textCopy.c_str(), -1);

    // ---- ② 结束旧组合 ----
    if (m_comp) {
      m_comp->EndComposition(ec);
      m_comp->Release();
      m_comp = nullptr;
    }
    if (FAILED(hrSet)) { range->Release(); return hrSet; }

    // ---- ③ 光标/选区移到刚上屏文字的末尾（关键！）----
    // 不做这一步，后面的 StartComposition 会把刚上屏的字包进新组合，
    // 随后 SetText(rest) 就把它替换掉了 —— 表现是「选孔、选亮，最后只剩亮」。
    range->Collapse(ec, TF_ANCHOR_END);
    {
      TF_SELECTION s2;
      ZeroMemory(&s2, sizeof(s2));
      s2.range = range;
      s2.style.ase = TF_AE_NONE;
      pic->SetSelection(ec, 1, &s2);
    }

    // ---- ④ 在这段（已空的）range 上开新组合，写入剩余拼音 ----
    // 【修】不再重新 GetSelection：同一 session 内它可能仍返回旧选区，
    // 那会把刚上屏的字包进组合。直接用塌缩后的 range 最可靠。
    if (!restCopy.empty()) {
      ITfContextComposition* cc = nullptr;
      if (SUCCEEDED(pic->QueryInterface(IID_ITfContextComposition, (void**)&cc))) {
        HRESULT h4 = cc->StartComposition(ec, range, (ITfCompositionSink*)this, &m_comp);
        cc->Release();
        if (SUCCEEDED(h4) && m_comp) {
          range->SetText(ec, 0, restCopy.c_str(), -1);
          SetDisplayAttr(pic, ec, range);
        } else {
          m_comp = nullptr;
          NysrfDbgLog(L"[fail] CommitAndRestartComp: StartComposition(rest) 失败");
        }
      }
    }
    range->Release();
    return S_OK;
  },
                               &hr);
  if (!ok) {
    wchar_t b[96];
    wsprintfW(b, L"[fail] CommitAndRestartComp hr=%08lX", (unsigned long)hr);
    NysrfDbgLog(b);
  }
  return ok;
}

bool CNysrfService::CommitText(ITfContext* pic, const wchar_t* text) {
  if (!pic) return false;
  // 同上：异步回退时 lambda 晚于本函数执行，按值捕获 + 拷贝字符串。
  const std::wstring textCopy = text ? text : L"";
  HRESULT hr;
  bool ok = RunEditSessionFlex(pic, m_tid, TF_ES_READWRITE,
                           [this, pic, textCopy](TfEditCookie ec) -> HRESULT {
                             ITfRange* range = nullptr;
                             if (m_comp) {
                               m_comp->GetRange(&range);
                             } else {
                               ITfInsertAtSelection* ias = nullptr;
                               if (FAILED(pic->QueryInterface(IID_ITfInsertAtSelection, (void**)&ias))) {
                                 NysrfDbgLog(L"[fail] CommitText: no ITfInsertAtSelection");
                                 return E_FAIL;
                               }
                               HRESULT hr2 = ias->InsertTextAtSelection(ec, 0, textCopy.c_str(), -1, &range);
                               ias->Release();
                               if (FAILED(hr2) || !range) {
                                 wchar_t b[96];
                                 wsprintfW(b, L"[fail] CommitText: InsertTextAtSelection hr=%08lX",
                                           (unsigned long)hr2);
                                 NysrfDbgLog(b);
                                 return E_FAIL;
                               }
                               ITfContextComposition* cc = nullptr;
                               if (SUCCEEDED(pic->QueryInterface(IID_ITfContextComposition, (void**)&cc))) {
                                 cc->StartComposition(ec, range, (ITfCompositionSink*)this, &m_comp);
                                 cc->Release();
                               }
                             }
                             if (!range) return E_FAIL;
                             HRESULT hrSet = range->SetText(ec, 0, textCopy.c_str(), -1);
                             if (FAILED(hrSet)) {
                               wchar_t b[96];
                               wsprintfW(b, L"[fail] CommitText: SetText hr=%08lX", (unsigned long)hrSet);
                               NysrfDbgLog(b);
                             }
                             if (m_comp) {
                               m_comp->EndComposition(ec);
                               m_comp->Release();
                               m_comp = nullptr;
                             }
                             range->Release();
                             // 必须把 SetText 的失败如实传出去：调用方据此决定不吞键
                             return hrSet;
                           },
                           &hr);
  if (!ok) {
    wchar_t b[96];
    wsprintfW(b, L"[fail] CommitText: edit session hr=%08lX ok=%d", (unsigned long)hr, ok ? 1 : 0);
    NysrfDbgLog(b);
  }
  return ok;
}

// 控制台专用：纯文本插入，不建组合。
// 为什么不走 CommitText：它会先 StartComposition 再 SetText —— 而 conhost 会把组合里的
// 文字当普通输入吃掉、又不结束组合（cmd 敲 ipconfig 出 iipconfig 的根因）。纯
// InsertTextAtSelection 没有组合，conhost 处理得很可靠（普通打字走的就是这条路）。
bool CNysrfService::CommitTextPlain(ITfContext* pic, const wchar_t* text) {
  if (!pic || !text || !text[0]) return false;

  // WPS（XLMAIN/OpusApp）：TSF 的两条插入通道都「假装成功但实际不写」——
  // 实测 keys 从 1 涨到 22（按键都收到了），单元格却一个字都没变。
  // ITfRange::SetText 返回 S_OK 但 WPS 忽略，所以回退链根本走不到第 ③ 级。
  // 对 WPS 直接走第 ③ 级：SendInput + KEYEVENTF_UNICODE 注入，完全不经 TSF。
  {
    HWND fg = GetForegroundWindow();
    wchar_t cls[160] = L"";
    bool isWps = false;
    if (fg && GetClassNameW(fg, cls, 160))
      isWps = (wcscmp(cls, L"XLMAIN") == 0 || wcscmp(cls, L"OpusApp") == 0) || ForceWpsForTest();
    if (isWps) {
      const size_t n = wcslen(text);
      if (n == 0 || n > 64) return false;
      // 【WPS 专用：四级注入，逐级尝试，成功即返回】
      // 之前跳过 ①② 是因为它们"返回 S_OK 但不写"；但那是在组合卡住的状态下测的。
      // 现在提交式通道完全不建组合，状态干净，值得把四条都试一遍。
      HRESULT hrLocal = E_FAIL;

      // ① ITfInsertAtSelection::InsertTextAtSelection
      bool ok1 = RunEditSession(pic, m_tid, TF_ES_SYNC | TF_ES_READWRITE,
        [&](TfEditCookie ec) -> HRESULT {
          ITfInsertAtSelection* ias = nullptr;
          if (FAILED(pic->QueryInterface(IID_ITfInsertAtSelection, (void**)&ias))) return E_FAIL;
          ITfRange* r = nullptr;
          HRESULT h = ias->InsertTextAtSelection(ec, 0, text, -1, &r);
          ias->Release();
          if (r) r->Release();
          hrLocal = h;
          return h;
        }, &hrLocal);
      NysrfDbgLog(ok1 ? L"[wps] commit via InsertTextAtSelection"
                      : L"[wps] InsertTextAtSelection failed, trying SetText");

      // ② 选中区 SetText
      if (!ok1) {
        bool ok2 = RunEditSession(pic, m_tid, TF_ES_SYNC | TF_ES_READWRITE,
          [&](TfEditCookie ec) -> HRESULT {
            TF_SELECTION sel; ULONG got = 0;
            if (FAILED(pic->GetSelection(ec, TF_DEFAULT_SELECTION, 1, &sel, &got)) || got == 0 || !sel.range)
              return E_FAIL;
            HRESULT h = sel.range->SetText(ec, 0, text, (LONG)wcslen(text));
            sel.range->Release();
            return h;
          }, &hrLocal);
        if (ok2) { NysrfDbgLog(L"[wps] commit via SetText"); return true; }
      } else {
        return true;
      }

      // ③ SendInput Unicode
      INPUT in[128] = {};
      for (size_t i = 0; i < n; ++i) {
        in[i * 2].type = INPUT_KEYBOARD;
        in[i * 2].ki.wVk = 0;
        in[i * 2].ki.wScan = text[i];
        in[i * 2].ki.dwFlags = KEYEVENTF_UNICODE;
        in[i * 2 + 1].type = INPUT_KEYBOARD;
        in[i * 2 + 1].ki.wVk = 0;
        in[i * 2 + 1].ki.wScan = text[i];
        in[i * 2 + 1].ki.dwFlags = KEYEVENTF_UNICODE | KEYEVENTF_KEYUP;
      }
      UINT sent = SendInput((UINT)(n * 2), in, sizeof(INPUT));
      NysrfDbgLog(sent == n * 2 ? L"[wps] commit via SendInput unicode"
                                : L"[wps] SendInput failed, trying WM_CHAR");

      // ④ WM_CHAR 投递给焦点窗口（TSF 的焦点窗口或前台窗口）
      HWND target = GetFocus();
      if (!target) target = GetForegroundWindow();
      if (target) {
        for (size_t i = 0; i < n; ++i) PostMessageW(target, WM_CHAR, (WPARAM)text[i], 1);
        NysrfDbgLog(L"[wps] commit via PostMessage(WM_CHAR)");
        return true;
      }
      NysrfDbgLog(L"[wps] commit 四条通道全失败");
      return false;
    }
  }

  // 其它宿主：三级回退（① InsertTextAtSelection → ② SetText → ③ SendInput）
  HRESULT hr = E_FAIL;
  bool ok = RunEditSession(pic, m_tid, TF_ES_SYNC | TF_ES_READWRITE,
                           [&](TfEditCookie ec) -> HRESULT {
                             // ①
                             ITfInsertAtSelection* ias = nullptr;
                             if (SUCCEEDED(pic->QueryInterface(IID_ITfInsertAtSelection, (void**)&ias))) {
                               ITfRange* range = nullptr;
                               HRESULT h1 = ias->InsertTextAtSelection(ec, 0, text, -1, &range);
                               ias->Release();
                               if (range) range->Release();
                               if (SUCCEEDED(h1)) return h1;
                               hr = h1;
                             }
                             // ②
                             TF_SELECTION sel;
                             ULONG got = 0;
                             if (SUCCEEDED(pic->GetSelection(ec, TF_DEFAULT_SELECTION, 1, &sel, &got)) &&
                                 got > 0 && sel.range) {
                               HRESULT h2 = sel.range->SetText(ec, 0, text, (LONG)wcslen(text));
                               sel.range->Release();
                               if (SUCCEEDED(h2)) return h2;
                               hr = h2;
                             }
                             return hr;
                           },
                           &hr);
  if (!ok) {
    // ③ 保底：Unicode 直接注入。不走 TSF，WPS 一定能收到。
    NysrfDbgLog(L"[fail] CommitTextPlain 前两级失败 -> SendInput unicode 兜底");
    size_t n = wcslen(text);
    if (n == 0 || n > 64) return false;
    INPUT in[128] = {};
    for (size_t i = 0; i < n; ++i) {
      in[i * 2].type = INPUT_KEYBOARD;
      in[i * 2].ki.wVk = 0;
      in[i * 2].ki.wScan = text[i];
      in[i * 2].ki.dwFlags = KEYEVENTF_UNICODE;
      in[i * 2 + 1].type = INPUT_KEYBOARD;
      in[i * 2 + 1].ki.wVk = 0;
      in[i * 2 + 1].ki.wScan = text[i];
      in[i * 2 + 1].ki.dwFlags = KEYEVENTF_UNICODE | KEYEVENTF_KEYUP;
    }
    if (SendInput((UINT)(n * 2), in, sizeof(INPUT)) == n * 2) return true;
    NysrfDbgLog(L"[fail] CommitTextPlain 三级全失败");
    return false;
  }
  return true;
}

bool CNysrfService::ClearComposition(ITfContext* pic) {
  if (!m_comp) return true;
  if (!pic) return false;
  HRESULT hr;
  bool ok = RunEditSession(pic, m_tid, TF_ES_SYNC | TF_ES_READWRITE,
                           [&](TfEditCookie ec) -> HRESULT {
                             ITfRange* range = nullptr;
                             if (SUCCEEDED(m_comp->GetRange(&range)) && range) {
                               range->SetText(ec, 0, L"", 0);
                               range->Release();
                             }
                             m_comp->EndComposition(ec);
                             m_comp->Release();
                             m_comp = nullptr;
                             return S_OK;
                           },
                           &hr);
  return ok;
}

// 焦点进入文档时挂接文本编辑监听（对齐 Weasel 的 _InitTextEditSink）
void CNysrfService::AdviseTextEditSink(ITfDocumentMgr* pdim) {
  UnadviseTextEditSink();
  if (!pdim) return;
  ITfContext* ctx = nullptr;
  if (FAILED(pdim->GetTop(&ctx)) || !ctx) return;
  ITfSource* src = nullptr;
  if (SUCCEEDED(ctx->QueryInterface(IID_ITfSource, (void**)&src))) {
    if (SUCCEEDED(src->AdviseSink(IID_ITfTextEditSink, (ITfTextEditSink*)this,
                                  &m_teSinkCookie))) {
      m_teCtx = ctx; // 持引用，退订时释放
    } else {
      ctx->Release();
    }
    src->Release();
  } else {
    ctx->Release();
  }
}

void CNysrfService::UnadviseTextEditSink() {
  if (m_teCtx && m_teSinkCookie != TF_INVALID_COOKIE) {
    ITfSource* src = nullptr;
    if (SUCCEEDED(m_teCtx->QueryInterface(IID_ITfSource, (void**)&src))) {
      src->UnadviseSink(m_teSinkCookie);
      src->Release();
    }
  }
  if (m_teCtx) { m_teCtx->Release(); m_teCtx = nullptr; }
  m_teSinkCookie = TF_INVALID_COOKIE;
}

void CNysrfService::CancelByApp() {
  if (m_lastDoc) {
    ITfContext* pic = nullptr;
    if (SUCCEEDED(m_lastDoc->GetTop(&pic)) && pic) {
      ClearComposition(pic);
      pic->Release();
    }
  }
  SendToPipe(NYSRF_REQ_CANCEL, nullptr, 0, 0, 0);
}

bool CNysrfService::ApplyReply(ITfContext* pic, const NysrfResp& r) {
  bool ok = true;
  if (r.commit[0]) {
    // 【分段上屏】commit 与 composing 同时有值：一次 session 内完成
    // 「上屏 commit + 用 comp 开新组合」，避免微信拒绝第二次会话。
    if (r.composing) {
      ok = CommitAndRestartComp(pic, r.commit, r.comp);
      if (!ok) NysrfDbgLog(L"[fail] CommitAndRestartComp");
      if (ok) {
        // 候选列表要跟着刷新（否则候选窗停在旧状态）
        std::vector<std::wstring> cs2;
        for (DWORD ci = 0; ci < r.candCount && ci < 9; ++ci) cs2.push_back(r.cand[ci].text);
        if (m_candui && m_uielemMgr) {
          ITfDocumentMgr* dim2 = nullptr;
          if (SUCCEEDED(pic->GetDocumentMgr(&dim2)) && dim2) {
            m_candui->Update(m_uielemMgr, dim2, cs2, (UINT)r.selCand, 9, r.comp);
            dim2->Release();
          }
        }
      }
      m_eng = r.english;
      return ok;
    }
    ok = CommitText(pic, r.commit);
    if (!ok) NysrfDbgLog(L"[fail] CommitText");
    // 【分段上屏】partial commit 时 commit 和 composing **会同时有值**：
    // 上屏「物」之后还要把剩下的「yima」显示成新的组合串。
    // 原来这里是 else-if，只处理 commit，新组合串被丢掉 ——
    // 表现就是候选窗停在旧状态、按数字键怎么选都没反应。
    // 【分段上屏】上屏 + 续组合必须合并成一次 edit session。
    // 拆成 CommitText + SetOrStartComp 两次会话，微信会拒绝第二次，
    // 表现为「选『孔』之后 liang 就没了」。
    if (ok && r.composing) {
      ok = CommitAndRestartComp(pic, L"", r.comp);
      if (!ok) NysrfDbgLog(L"[fail] CommitAndRestartComp (partial)");
    }
  } else if (r.composing) {
    ok = SetOrStartComp(pic, r.comp);
    if (!ok) NysrfDbgLog(L"[fail] SetOrStartComp");
    // 把候选交给系统/宿主渲染（ITfCandidateListUIElement + 搜索集成）
    std::vector<std::wstring> cs;
    for (DWORD ci = 0; ci < r.candCount && ci < 9; ++ci) cs.push_back(r.cand[ci].text);
    if (m_searchFn) m_searchFn->SetCandidates(cs);
    // 【关键】CoreWindow 宿主（开始菜单/搜索框）会通过 ITfCandidateListUIElement
    // 接管候选渲染，用它自己的样式画一个白框 —— 我们的主题窗口反而被抑制
    // （service.cpp 里 appDraws 判断）。用户反馈搜索框候选窗没有皮肤就是这个。
    // 所以对 CoreWindow 宿主**不把候选交给宿主**，让它走我们自己的主题窗口。
    // 【必须恢复】不能在 CoreWindow 宿主下跳过 m_candui->Update ——
    // 那样宿主拿不到组合串和候选，直接表现为打不出汉字（用户实测）。
    // 双窗口重叠问题改用位置区分解决，不牺牲输入功能。
    if (m_candui && m_uielemMgr) {
      ITfDocumentMgr* dim = nullptr;
      if (pic && SUCCEEDED(pic->GetDocumentMgr(&dim)) && dim) {
        m_candui->Update(m_uielemMgr, dim, cs, (UINT)r.selCand, 9, r.comp);
        dim->Release();
      }
    } else {
      static bool logged = false;
      if (!logged) {
        logged = true;
        NysrfDbgLog(L"[candui] no ITfUIElementMgr -> host cannot draw candidates");
      }
    }

    // 宿主在 UIless 模式下自己画（搜索结果框就是）：不能再叠加我们自己的窗口
    const bool appDraws = (m_candui && m_candui->AppDrawing());
    if (appDraws) {
      static bool loggedDraw = false;
      if (!loggedDraw) {
        loggedDraw = true;
        NysrfDbgLog(L"[candui] host draws inline -> suppress own candidate window");
      }
    }

    // CoreWindow 宿主且宿主不自绘：桌面浮窗会被开始菜单盖住，改用**本进程内**的候选窗
    // 【根因】原来的条件是 IsCoreWindowHost(pic) && !appDraws —— 但 appDraws
    // 来自 m_candui->m_appDraws，是**粘性状态**：宿主一旦接管过候选渲染就一直为 true，
    // 于是 bridge 窗口永远不显示，用户看到的是 Windows 自己的白框。
    // 对 CoreWindow 宿主（开始菜单/搜索框）我们**主动**接管渲染，不再看 appDraws。
    {
      wchar_t dbg[160];
      wsprintfW(dbg, L"[bridge] core=%d appDraws=%d composing=%d cands=%lu ok=%d",
                IsCoreWindowHost(pic) ? 1 : 0, appDraws ? 1 : 0, r.composing ? 1 : 0,
                (unsigned long)r.candCount, ok ? 1 : 0);
      NysrfDbgLog(dbg);
    }
    // 【架构修正】CoreWindow 宿主也不再用进程内 bridge 窗口（AppContainer 里显示不可靠），
    // 统一由 nysrf_server 的桌面候选窗渲染 —— 那条路径的皮肤/主题是正常的。
    // 【恢复原始条件】之前被我改成 false && 导致搜索框里根本没有候选窗。
    // 原逻辑：宿主不自绘候选（!appDraws）时，用我们自己的 bridge 窗口。
    // 用户看到的那个白框其实就是这个窗口 —— 它的主题绘制已在 bridge 里修好
    // （尺寸 620x80、GDI+ 画到内存 DC 再 BitBlt、主题名匹配 -6 修正）。
    // 【用户要求：只用引擎窗口，不用 bridge】这里永久关闭 bridge 通道。
    if (false && ok && IsCoreWindowHost(pic) && !appDraws) {
      if (r.candCount > 0) {
        std::wstring cands[9];
        DWORD cn = 0;
        for (DWORD ci = 0; ci < r.candCount && ci < 9; ++ci) cands[cn++] = r.cand[ci].text;
        // 搜狗原位：面板内、搜索框正上方。bridge 会把前台窗口设为 owner，
        // 让候选窗成为开始菜单的 owned window 压在面板上。
        int bx = 90, by = 1190;
        NysrfBridgeShowCand(cands, (int)cn, (int)r.selCand, r.comp, bx, by,
                          (int)r.pageIndex, (int)(r.pageCount ? r.pageCount : 1));
        wchar_t b[128];
        wsprintfW(b, L"[bridge] show at (%d,%d) fg=%p", bx, by, (void*)GetForegroundWindow());
        NysrfDbgLog(b);
      } else {
        NysrfBridgeHideCand();
      }
    }
  } else if (m_comp) {
    ok = ClearComposition(pic);
    if (m_candui && m_uielemMgr) m_candui->End(m_uielemMgr);
    if (!ok) NysrfDbgLog(L"[fail] ClearComposition");
  }
  m_eng = r.english;
  return ok;
}

// Caps Lock 自我跟踪：某些宿主（微信/Chromium 类）里 GetKeyState 读到 0，
// 但 TIP 仍能收到 VK_CAPITAL 按下事件 —— 靠它翻转自己的标记。
void CNysrfService::SendToPipe(DWORD type, ITfContext* pic, UINT vk, UINT scan, BYTE down) {
  NysrfKeyReq req{};
  req.vkey = vk;
  req.scan = scan;
  req.down = down;
  if (pic && GetCaretRect(pic, &req.caret)) req.scan |= 0x100; // bit8 = caret 有效
  NysrfResp resp{};
  m_pipe.Request(type, req, &resp);
}
