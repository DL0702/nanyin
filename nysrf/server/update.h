#pragma once
#include <windows.h>
#include <string>

#define NYSRF_WM_UPDATE (WM_APP + 4)

struct UpdateInfo {
  bool ok = false;
  bool newer = false;
  bool manual = false;
  std::wstring local;
  std::wstring remote;
  std::wstring pageUrl;
  std::wstring setupUrl;
  std::wstring error;
};

std::wstring UpdateLocalVersion();
bool UpdateAutoOn();
void UpdateSetAuto(bool on);
const wchar_t* UpdateStatusText();
void UpdateInit(HWND mainWnd);
void UpdateShutdown();
void UpdateOnTimer();
void UpdateCheckNow(bool manual);
void UpdateOpenPage();
void UpdateApplyResult(UpdateInfo* info);
bool UpdateProbe(UpdateInfo* out);
