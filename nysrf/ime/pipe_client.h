#pragma once
#include "common/ipc.h"

// 自愈：命名管道不存在时，尝试拉起与本 DLL 同目录的 nysrf_server.exe。
//   waitMs > 0：最多等待 waitMs 毫秒等管道出现后再返回。
//   waitMs = 0：只发起启动，不等待（用于激活路径，避免拖慢激活）。
// 返回值：管道当前是否可用。
// 内部带节流（同一进程内最快每 4 秒才真正 CreateProcess 一次），
// 因此可以安全地在按键热路径里调用。
bool NysrfEnsureServer(int waitMs);

// DLL 侧命名管道客户端：进程内单连接，懒建立，失败即降级直通
class NysrfPipeClient {
public:
  ~NysrfPipeClient();
  bool Request(DWORD type, const NysrfKeyReq& req, NysrfResp* resp);
  void Reset();

private:
  bool Ensure();
  HANDLE m_h = nullptr;
  HANDLE m_ovEvent = nullptr; // 复用，避免每次按键 CreateEvent/CloseHandle
  CRITICAL_SECTION m_cs;
  bool m_csInit = false;
};
