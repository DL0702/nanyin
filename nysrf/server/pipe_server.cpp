#include "server/pipe_server.h"
#include "server/engine.h"
#include "server/candwindow.h"

#include <atomic>   // A3: g_stop 用原子量
#include <sddl.h>    // ConvertStringSecurityDescriptorToSecurityDescriptorW（管道 DACL）

#pragma comment(lib, "advapi32.lib")

extern EngineShared g_engineShared;
extern HWND g_hMainUi;

// 命名管道服务端。
//
// 曾经这里是「单客户端」：CreateNamedPipeW(..., nMaxInstances = 1, ...)，一次只服务一条
// 连接。而 DLL 侧连接成功后会一直持有句柄，于是**第一个用到引擎的程序会把那条唯一的连接
// 独占掉**，之后所有程序（记事本、浏览器、ZCode…）拿到的都是 ERROR_PIPE_BUSY，
// Request 失败 → OnKeyDown 只能 eat=FALSE → 按键原样穿透＝打出裸字母。
// 表现就是"时好时坏"：被测程序恰好是持有连接的那个才能出汉字。
//
// 现在改成多实例 + 每条连接一个工作线程；引擎是全局单例，用临界区串行化。

// 允许 AppContainer 应用（开始菜单搜索、设置等）连接本管道。
// CreateNamedPipeW 默认只给本用户；AppContainer 的令牌被限制，不在默认 DACL 里，
// 于是那些界面里我们的 TIP 连不上引擎 -> 打不出中文。


// 允许 AppContainer 应用（开始菜单搜索等）连接本管道。
static SECURITY_ATTRIBUTES* PipeSecurity() {
  static SECURITY_ATTRIBUTES sa = {};
  static bool built = false;
  if (built) return &sa;
  PSECURITY_DESCRIPTOR sd = nullptr;
  const wchar_t* sddl = L"D:(A;;GA;;;SY)(A;;GA;;;BA)(A;;GA;;;WD)(A;;GA;;;AC)";
  if (ConvertStringSecurityDescriptorToSecurityDescriptorW(sddl, SDDL_REVISION_1, &sd, nullptr)) {
    sa.nLength = sizeof(sa);
    sa.lpSecurityDescriptor = sd;
    sa.bInheritHandle = FALSE;
    built = true;
    return &sa;
  }
  return nullptr;
}

namespace {
std::atomic<bool> g_stop{false};   // A3: 原 volatile bool —— 跨线程轮询需内存序保证

// ==================== 黑匣子（崩溃取证用） ====================
// 目的：引擎周期性崩溃（ntdll 0xc0000005，offset 0x649f6）但拿不到调用栈。
// 设计原则：**绝不影响输入路径的性能**。
//   · 每次请求只往一个 4096 槽的环形缓冲里写 20 字节（原子自增取槽，无锁、无分配）
//   · 一个后台线程每 1 秒把新条目追加写到 C:\ProgramData\nysrf\blackbox.log
//   · 崩溃后最后一次落盘（最多 1 秒前）就是现场
// 记录：tick / tid / 操作类型 / 附加字段 / 引擎调用前后的标记
struct BbEntry {
  DWORD tick;
  DWORD tid;
  DWORD type;
  DWORD a;
  DWORD b;
};
constexpr LONG kRingSize = 4096;
BbEntry g_bb[kRingSize] = {};
std::atomic<LONG> g_bbSeq{0};
HANDLE g_bbThread = nullptr;

// type: 1=进入 EngineOnKey 2=离开 EngineOnKey 3=会话开始 4=会话结束 5=EngineSnapshot
//       6=EngineReset 7=NewConnection 8=ExitConnection 9=UnknownType
inline void BbRecord(DWORD type, DWORD a = 0, DWORD b = 0) {
  const LONG i = g_bbSeq.fetch_add(1, std::memory_order_relaxed) & (kRingSize - 1);
  g_bb[i].tick = GetTickCount();
  g_bb[i].tid = GetCurrentThreadId();
  g_bb[i].type = type;
  g_bb[i].a = a;
  g_bb[i].b = b;
}

DWORD WINAPI BbFlusher(LPVOID) {
  std::string path = "C:\\ProgramData\\nysrf\\blackbox.log";
  HANDLE f = CreateFileA(path.c_str(), FILE_APPEND_DATA,
                         FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                         OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (f == INVALID_HANDLE_VALUE) return 0;
  LONG last = 0;
  while (!g_stop.load(std::memory_order_relaxed)) {
    Sleep(1000);
    const LONG now = g_bbSeq.load(std::memory_order_relaxed);
    if (now <= last) continue;
    LONG start = now - last > kRingSize ? now - kRingSize : last;
    std::string buf;
    buf.reserve((now - start) * 40);
    char line[128];
    for (LONG i = start; i < now; ++i) {
      const BbEntry& e = g_bb[i & (kRingSize - 1)];
      int n = wsprintfA(line, "[%lu] tid=%lu type=%lu a=%lu b=%lu\r\n",
                        e.tick, e.tid, e.type, e.a, e.b);
      buf.append(line, n);
    }
    DWORD put = 0;
    WriteFile(f, buf.data(), (DWORD)buf.size(), &put, nullptr);
    FlushFileBuffers(f);
    last = now;
  }
  CloseHandle(f);
  return 0;
}

// A4: 并发客户端线程上限（原来是每个连接无条件 CreateThread，异常场景可能线程爆炸）
constexpr LONG kMaxClientThreads = 64;
std::atomic<LONG> g_clientThreads{0};
HANDLE g_thread = nullptr;
CRITICAL_SECTION g_engineCs;

bool ReadExact(HANDLE h, void* buf, DWORD len) {
  DWORD got = 0;
  return ReadFile(h, buf, len, &got, nullptr) && got == len;
}
bool WriteExact(HANDLE h, const void* buf, DWORD len) {
  DWORD put = 0;
  return WriteFile(h, buf, len, &put, nullptr) && put == len;
}
void PostState(const NysrfResp& r, const RECT& caret, bool haveCaret) {
  // 带上当前前台窗口：UI 侧据此判断这条状态是否还该显示（见 UiUpdate::fgHwnd）
  UiUpdate* u = new UiUpdate{r, caret, haveCaret, GetForegroundWindow()};
  PostMessageW(g_hMainUi, NYSRF_WM_STATE, 0, (LPARAM)u);
}

// 引擎的共享数据（词库/字频/用户词）是只读+临界区保护的；
// 组合态则**每个连接一份 Engine 会话**，互不串味。
// g_activeSession = 最近处理过按键的那个会话，状态窗的 中/A 反映它。
Engine* g_activeSession = nullptr;

// 有几个客户端把本输入法激活了（用户切到 nysrf）。>0 才显示状态窗 ——
// 否则用户切走别的输入法后，那个 中/半/。/≡ 的小条还一直挂在屏幕右下角。
volatile LONG g_activeClients = 0;

void SetImeActive(BOOL on) {
  if (on) {
    InterlockedIncrement(&g_activeClients);
  } else if (InterlockedDecrement(&g_activeClients) < 0) {
    InterlockedExchange(&g_activeClients, 0); // 别掉到负数
  }
  const LONG n = g_activeClients;
  PostMessageW(g_hMainUi, NYSRF_WM_ACTIVE, n > 0 ? 1 : 0, 0);
}


void EngineOnKey(Engine& e, const NysrfKeyReq& req, NysrfResp* resp) {
  BbRecord(1, req.vkey, req.down);      // 1 = 进入 EngineOnKey
  EnterCriticalSection(&g_engineCs);
  g_activeSession = &e;
  e.OnKey(req, resp);
  LeaveCriticalSection(&g_engineCs);
  BbRecord(2, resp ? (DWORD)resp->eat : 0, resp ? (DWORD)resp->candCount : 0); // 2 = 离开
}
void EngineSnapshot(Engine& e, NysrfResp* resp) {
  EnterCriticalSection(&g_engineCs);
  e.Snapshot(resp);
  LeaveCriticalSection(&g_engineCs);
}
bool EngineReset(Engine& e, bool* english) {
  EnterCriticalSection(&g_engineCs);
  e.Reset();
  bool en = e.english;
  LeaveCriticalSection(&g_engineCs);
  if (english) *english = en;
  return true;
}

// 一条客户端连接的服务循环（由 NysrfPipeThread 为每条连接单独起线程）
DWORD WINAPI ClientThread(LPVOID param) {
  // A4: 进入时计数已在线程创建处 +1，这里负责所有退出路径都减回去（用 RAII 保证不吃饭）
  struct ThreadGuard {
    ~ThreadGuard() { g_clientThreads.fetch_sub(1, std::memory_order_relaxed); }
  } guard;
  HANDLE pipe = (HANDLE)param;
  // 每条连接一个会话：A 打了一半的拼音不会串进 B 的上屏
  Engine session;
  session.sh = &g_engineShared;
  session.english = g_engineShared.defaultEnglish; // 属性设置「中文/英文」定的默认态
  bool wasActive = false; // 本连接是否处于"已激活"状态，断开时要撤销
  DWORD lastActive = GetTickCount();
  NysrfMsgHdr hdr{};
  while (!g_stop.load(std::memory_order_relaxed)) {
    // 【已回退到纯阻塞读 —— 2026-12-10】
    // 12-03 我为了"空闲超时回收"引入了 overlapped ReadFile + CancelIoEx。
    // 之后引擎开始周期性崩溃（12-07 17:12、12-10 17:28），
    // 事件日志里都是 nysrf_server.exe / ntdll.dll / 0xc0000005 / offset 0x649f6，
    // 12-03 之前引擎稳定运行几个月没有这类崩溃。
    // 说明问题就出在这套异步 IO 的取消/回收时序上：
    //   · CancelIoEx 只是"请求取消"，不同步等待
    //   · 随后 CloseHandle + 栈帧回收，内核 IO 仍可能写 &hdr
    //   · 无论怎么补等待，只要是在"超时后取消"这条路径上，就有竞态窗口
    // 与其继续在这个模式上打补丁，不如**彻底不用异步 IO**：
    //   单纯 ReadFile 阻塞读，客户端断开时 ReadFile 会立刻失败返回，循环自然结束。
    // 空闲连接不主动回收 —— 换来引擎不崩。线程数由 kMaxClientThreads=64 兜底。
    //
    // 代价：不再有 60 秒空闲回收，长期持有连接的进程会占一个线程。
    // 但实测线程数一直稳定在 27-28，没有增长问题，所以这个代价可以接受。
    {
      NysrfMsgHdr h2{};
      if (!ReadExact(pipe, &h2, sizeof(h2)) || h2.magic != NYSRF_PIPE_MAGIC) break;
      hdr = h2;
    }
    lastActive = GetTickCount();
    NysrfKeyReq req{};
    NysrfResp resp{};
    bool valid = true;
    switch (hdr.type) {
      case NYSRF_REQ_KEY:
        valid = ReadExact(pipe, &req, sizeof(req));
        if (valid) {
          EngineOnKey(session, req, &resp);
          // 只在**按下**时更新候选窗。按键抬起也必须发给引擎（Shift 独击切中/英就靠它），
          // 但抬起的回复里 composing=0（Engine::OnKey 开头 ZeroMemory 后直接 return），
          // 照着它更新界面就会把候选窗收起来 —— 表现为"每按一个字母候选窗闪一下"。
          // Shift 抬起例外：那时模式可能变了，状态窗要跟着更新。
          // scan bit8 = DLL 标记的"caret 有效"：取不到可靠光标时 don't move，
          // 别让 {0,0,0,0} 把候选窗拽到屏幕左上角（Word/Excel 打字闪烁的根因）。
          if (req.down || req.vkey == VK_SHIFT)
            PostState(resp, req.caret, (req.scan & 0x100) != 0);
        }
        break;
      case NYSRF_REQ_QUERY:
        valid = ReadExact(pipe, &req, sizeof(req));
        if (valid) EngineSnapshot(session, &resp);
        break;
      case NYSRF_REQ_CANCEL:
        valid = ReadExact(pipe, &req, sizeof(req));
        if (valid) {
          bool en = false;
          EngineReset(session, &en);
          resp.english = en;
          PostState(resp, req.caret, true);
        }
        break;
      case NYSRF_REQ_ACTIVE:
        valid = ReadExact(pipe, &req, sizeof(req));
        if (valid) {
          wasActive = req.vkey != 0;
          SetImeActive(wasActive ? TRUE : FALSE);
        }
        break;
      default:
        valid = false;
        break;
    }
    if (!valid) break;
    NysrfMsgHdr rh{NYSRF_PIPE_MAGIC, NYSRF_RESP, sizeof(resp)};
    if (!WriteExact(pipe, &rh, sizeof(rh)) || !WriteExact(pipe, &resp, sizeof(resp))) break;
    // 命名管道上 FlushFileBuffers 会等到对端读完，按键热路径不再调用。
  }
  // 断开：若状态窗还指着这个会话，摘掉引用，避免悬垂
  EnterCriticalSection(&g_engineCs);
  if (g_activeSession == &session) g_activeSession = nullptr;
  // Shift 独击待决也指向本会话：不清掉的话 300ms 内定时器会摸到已析构的 Engine
  if (g_engineShared.shiftPendingSession == &session) {
    g_engineShared.shiftPendingAt = 0;
    g_engineShared.shiftPendingSession = nullptr;
  }
  LeaveCriticalSection(&g_engineCs);
  if (wasActive) SetImeActive(FALSE); // 客户端异常退出也不能让状态窗一直留着
  UiHideCand(); // 会话断开时收起候选窗，避免残留一个空胶囊
  FlushFileBuffers(pipe);
  DisconnectNamedPipe(pipe);
  CloseHandle(pipe);
  return 0;
}

} // namespace

// 状态窗点「中/A」：切换最近活动会话的中英模式（多客户端下没有"全局唯一"的中英态）
void NysrfToggleActiveEnglish() {
  EnterCriticalSection(&g_engineCs);
  if (g_activeSession) g_activeSession->english = !g_activeSession->english;
  LeaveCriticalSection(&g_engineCs);
}

// ---- 属性设置页的存取接口（注册表持久化 + 立即生效） ----
// 注册表 helper：main.cpp 的 RegSetDword 是 static，这里自己带一份小实现。
static void PsRegSetDword(const wchar_t* name, DWORD v) {
  HKEY hk;
  if (RegCreateKeyW(HKEY_CURRENT_USER, L"Software\\nysrf", &hk) == ERROR_SUCCESS) {
    RegSetValueExW(hk, name, 0, REG_DWORD, (const BYTE*)&v, sizeof(v));
    RegCloseKey(hk);
  }
}
static DWORD PsRegGetDword(const wchar_t* name, DWORD def) {
  DWORD v = def, cb = sizeof(v);
  if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\nysrf", name, RRF_RT_REG_DWORD, nullptr, &v,
                   &cb) == ERROR_SUCCESS)
    return v;
  return def;
}

bool NysrfQueryEnglish() {
  EnterCriticalSection(&g_engineCs);
  const bool en = g_activeSession ? g_activeSession->english
                                  : g_engineShared.defaultEnglish;
  LeaveCriticalSection(&g_engineCs);
  return en;
}

void NysrfSetEnglishDefault(bool en) {
  PsRegSetDword(L"DefaultEnglish", en ? 1 : 0);
  EnterCriticalSection(&g_engineCs);
  g_engineShared.defaultEnglish = en;
  if (g_activeSession) g_activeSession->english = en; // 活动会话立即跟上
  LeaveCriticalSection(&g_engineCs);
}

void NysrfSetTraditional(bool on) {
  PsRegSetDword(L"Traditional", on ? 1 : 0);
  g_engineShared.traditional = on; // 只读标志，赋值即可，下一键的出口转换就生效
}

void NysrfSetFullWidth(bool on) {
  PsRegSetDword(L"FullWidth", on ? 1 : 0);
  g_engineShared.fullWidth = on;
  UiSetFullWidthUi(on); // 状态栏第二格 半/全 立即跟上（设置页/状态栏点击共用）
}

bool NysrfQueryFullWidth() {
  return g_engineShared.fullWidth;
}

// Shift 独击的"按下兜底"：Chromium 类应用（Edge/WebView2/ZCode 实测）只把 Shift 按下
// 转发给 TIP，抬起根本不来 —— 只靠抬起切换在这类应用里永远切不动。按下后 300ms 仍没有
// 组合键/抬起/后续按键来取消或解决，就当作独击切模式。由主窗口 60ms 定时器驱动。
void NysrfShiftTimerTick() {
  EnterCriticalSection(&g_engineCs);
  EngineShared* sh = &g_engineShared;
  if (sh->shiftPendingAt == 0) {
    LeaveCriticalSection(&g_engineCs);
    return;
  }
  const DWORD now = GetTickCount();
  Engine* e = sh->shiftPendingSession;
  if (!e || now - sh->shiftPendingAt < 300) {
    LeaveCriticalSection(&g_engineCs);
    return;
  }
  // Shift 还按着就继续等：按住不放是选择/大写，不是独击。
  if (GetAsyncKeyState(VK_SHIFT) & 0x8000) {
    LeaveCriticalSection(&g_engineCs);
    return;
  }
  // 按下 Shift 期间出现过鼠标按键/滚轮 -> 是在选择（框选/点选/Shift+滚轮），不切。
  if (sh->lastMouseTick != 0 && (LONG)(sh->lastMouseTick - sh->shiftPendingAt) >= 0) {
    sh->shiftPendingAt = 0;
    sh->shiftPendingSession = nullptr;
    LeaveCriticalSection(&g_engineCs);
    return;
  }
  // 长按（>800ms）同样按选择/大写处理。
  if (now - sh->shiftPendingAt > 800) {
    sh->shiftPendingAt = 0;
    sh->shiftPendingSession = nullptr;
    LeaveCriticalSection(&g_engineCs);
    return;
  }
  sh->shiftPendingAt = 0;
  sh->shiftPendingSession = nullptr;
  const bool combo = e->lastShiftedKeyTick != 0 && (now - e->lastShiftedKeyTick) <= 500;
  if (!combo) {
    if (e->composing) {
      // Chromium/Electron 只有 Shift 按下、没有抬起：把“组合中 Shift 独击 ->
      // 当前拼音 raw 当英文上屏 + 切英文”挂起。下一次按键请求的回复用
      // passThrough+commit 把它带给 DLL 上屏，并把该键原样交还应用。
      e->pendingShiftEnglish = true;
      e->pendingShiftText = e->raw;
      e->Reset();
      e->english = !e->english;
    } else {
      e->english = !e->english;
    }
    e->lastAutoToggleTick = now;
    // 状态窗的中/A 立即跟上；没有光标信息（haveCaret=false）就停在原位
    if (g_activeSession == e) {
      NysrfResp resp{};
      e->Snapshot(&resp);
      RECT caret = {};
      PostState(resp, caret, false);
    }
  }
  LeaveCriticalSection(&g_engineCs);
}

void NysrfEngineLock() { EnterCriticalSection(&g_engineCs); }
void NysrfEngineUnlock() { LeaveCriticalSection(&g_engineCs); }

static void EnsureEngineCs() {
  static LONG once = 0;
  if (InterlockedCompareExchange(&once, 1, 0) == 0) InitializeCriticalSection(&g_engineCs);
}

DWORD WINAPI NysrfPipeThread(LPVOID) {
  EnsureEngineCs();
  while (!g_stop.load(std::memory_order_relaxed)) {
    HANDLE pipe = CreateNamedPipeW(
        NYSRF_PIPE_NAME, PIPE_ACCESS_DUPLEX, PIPE_TYPE_MESSAGE | PIPE_READMODE_MESSAGE | PIPE_WAIT,
        PIPE_UNLIMITED_INSTANCES, sizeof(NysrfMsgHdr) + sizeof(NysrfResp),
        sizeof(NysrfMsgHdr) + sizeof(NysrfKeyReq), 0, PipeSecurity());
    if (pipe == INVALID_HANDLE_VALUE) {
      Sleep(500);
      continue;
    }
    if (ConnectNamedPipe(pipe, nullptr) ? TRUE : GetLastError() == ERROR_PIPE_CONNECTED) {
      // 把这条连接交给工作线程，主循环立刻回去创建下一个实例，
      // 这样多个程序可以同时连着引擎，不会再互相饿死。
      // A4: 超过上限就拒绝这条连接（宁可让这个程序暂时用备用方案，也不要线程爆炸）
      if (g_clientThreads.fetch_add(1, std::memory_order_relaxed) >= kMaxClientThreads) {
        g_clientThreads.fetch_sub(1, std::memory_order_relaxed);
        FlushFileBuffers(pipe);
        DisconnectNamedPipe(pipe);
        CloseHandle(pipe);
        Sleep(200);
        continue;
      }
      HANDLE th = CreateThread(nullptr, 0, ClientThread, pipe, 0, nullptr);
      if (th) {
        CloseHandle(th); // 线程自会结束，句柄不再需要
        continue;
      }
      g_clientThreads.fetch_sub(1, std::memory_order_relaxed); // 创建失败要还回去
    }
    FlushFileBuffers(pipe);
    DisconnectNamedPipe(pipe);
    CloseHandle(pipe);
  }
  return 0;
}

void NysrfPipeStart() {
  if (g_thread) return;
  EnsureEngineCs();
  EngineSetPersistLock(&NysrfEngineLock, &NysrfEngineUnlock);
  EngineStartUserPersist(&g_engineShared);
  g_stop.store(false, std::memory_order_relaxed);
  g_thread = CreateThread(nullptr, 0, NysrfPipeThread, nullptr, 0, nullptr);
  // 黑匣子落盘线程（每 1 秒把内存环形缓冲追加到 blackbox.log）
  if (!g_bbThread)
    g_bbThread = CreateThread(nullptr, 0, BbFlusher, nullptr, 0, nullptr);
}

void NysrfPipeStop() {
  EngineStopUserPersist();
  g_stop.store(true, std::memory_order_relaxed);
  if (g_thread) {
    // 唤醒阻塞中的 ConnectNamedPipe：连一下即退出（会被工作线程接走，随即因 g_stop 结束）
    HANDLE w = CreateFileW(NYSRF_PIPE_NAME, GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING,
                           0, nullptr);
    if (w != INVALID_HANDLE_VALUE) CloseHandle(w);
    WaitForSingleObject(g_thread, 2000);
    CloseHandle(g_thread);
    g_thread = nullptr;
  }
}
