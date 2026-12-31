#include <stdio.h>
#include "server/update.h"

int wmain() {
  UpdateInfo info;
  const bool ok = UpdateProbe(&info);
  wprintf(L"local=%s\n", info.local.c_str());
  wprintf(L"remote=%s\n", info.remote.c_str());
  wprintf(L"ok=%d newer=%d\n", ok ? 1 : 0, info.newer ? 1 : 0);
  if (!info.error.empty()) wprintf(L"error=%s\n", info.error.c_str());
  if (!ok) return 2;
  return info.newer ? 3 : 0;
}
