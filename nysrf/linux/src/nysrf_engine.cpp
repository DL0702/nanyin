// nysrf_engine.cpp —— Linux 引擎门面实现（按 Engine 的真实 API 写）
//
// 真实签名（server/engine.h）：
//   bool EngineLoadShared(EngineShared* sh, const std::wstring& dataDir);
//   void Engine::OnKey(const NysrfKeyReq& k, NysrfResp* out);
//   void Engine::Reset();  void Engine::Snapshot(NysrfResp*);
//   void Engine::SaveUserDict();   // public
#include "nysrf_engine.h"
#include "posix_compat.h"

#include <sys/stat.h>
#include <unistd.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "server/engine.h"

namespace {

void EnsureDir(const std::string& d) {
  std::string cur;
  for (char c : d) {
    cur.push_back(c);
    if (c == '/') mkdir(cur.c_str(), 0755);
  }
  mkdir(cur.c_str(), 0755);
}

std::string HomeDir() {
  const char* h = getenv("HOME");
  return h ? std::string(h) : std::string(".");
}

NysrfResult FromResp(const NysrfResp& resp) {
  NysrfResult r;
  r.composing = resp.composing != 0;
  r.english = resp.english != 0;
  r.comp = resp.comp;
  r.commit = resp.commit;
  r.pageIndex = (int)resp.pageIndex;
  r.pageCount = resp.pageCount ? (int)resp.pageCount : 1;
  r.selCand = (int)resp.selCand;
  r.selStart = (int)resp.selStart;
  r.selEnd = (int)resp.selEnd;
  for (DWORD i = 0; i < resp.candCount && i < 9; ++i)
    r.cands.push_back({resp.cand[i].text, resp.cand[i].comment});
  return r;
}

}  // namespace

struct NysrfEngine::Impl {
  EngineShared sh{};
  Engine eng;
  bool loaded = false;
  bool english = false;
  std::string dataDir;
  std::string confDir;
  std::string confPath;
};

NysrfEngine::NysrfEngine() : m_impl(new Impl) {
  m_impl->confDir = HomeDir() + "/.config/nysrf";
  m_impl->confPath = m_impl->confDir + "/nysrf.conf";
}

NysrfEngine::~NysrfEngine() {
  if (m_impl && m_impl->loaded) {
    EngineFlushUserData(&m_impl->sh);
    m_impl->eng.SaveUserDict();
    SaveConfig();
  }
}

bool NysrfEngine::Load(const std::string& dataDir) {
  m_impl->dataDir = dataDir;
  if (!EngineLoadShared(&m_impl->sh, NysrfFromUtf8(dataDir))) return false;
  m_impl->eng.sh = &m_impl->sh;
  m_impl->loaded = true;
  LoadConfig();
  m_impl->english = m_impl->sh.defaultEnglish;
  m_impl->eng.english = m_impl->english;
  return true;
}

bool NysrfEngine::LoadConfig() {
  FILE* f = fopen(m_impl->confPath.c_str(), "rb");
  if (!f) return false;
  char line[512];
  while (fgets(line, sizeof(line), f)) {
    char* eq = strchr(line, '=');
    if (!eq) continue;
    *eq = 0;
    const std::string k = line;
    std::string v = eq + 1;
    while (!v.empty() && (v.back() == '\n' || v.back() == '\r' || v.back() == ' ')) v.pop_back();
    const bool on = (v == "1" || v == "true" || v == "on");
    if (k == "traditional") m_impl->sh.traditional = on;
    else if (k == "fullWidth") m_impl->sh.fullWidth = on;
    else if (k == "english") m_impl->english = on;
    else if (k == "fuzzy") m_impl->sh.fuzzy = on;
    else if (k == "shuangpin") m_impl->sh.shuangpin = on;
    else if (k == "enSuggest") m_impl->sh.enSuggest = on;
    else if (k == "horizontal") m_impl->sh.horizontal = on;
  }
  fclose(f);
  m_impl->eng.horizontal = m_impl->sh.horizontal;
  return true;
}

bool NysrfEngine::SaveConfig() {
  EnsureDir(m_impl->confDir);
  FILE* f = fopen(m_impl->confPath.c_str(), "wb");
  if (!f) return false;
  fprintf(f, "# nysrf 拼音输入法配置（Linux）\n");
  fprintf(f, "traditional=%d\n", m_impl->sh.traditional ? 1 : 0);
  fprintf(f, "fullWidth=%d\n", m_impl->sh.fullWidth ? 1 : 0);
  fprintf(f, "english=%d\n", m_impl->english ? 1 : 0);
  fprintf(f, "fuzzy=%d\n", m_impl->sh.fuzzy ? 1 : 0);
  fprintf(f, "shuangpin=%d\n", m_impl->sh.shuangpin ? 1 : 0);
  fprintf(f, "enSuggest=%d\n", m_impl->sh.enSuggest ? 1 : 0);
  fprintf(f, "horizontal=%d\n", m_impl->sh.horizontal ? 1 : 0);
  fclose(f);
  return true;
}

NysrfResult NysrfEngine::Key(char vk, bool shift, bool ctrl, bool alt, bool caps) {
  NysrfResult r;
  if (!m_impl->loaded) return r;
  NysrfKeyReq req{};
  req.vkey = (UINT)(unsigned char)toupper((unsigned char)vk);
  req.down = 1;
  if (shift) req.shift = 1;
  if (ctrl) req.ctrl = 1;
  if (alt) req.alt = 1;
  if (caps) req.down |= 2;   // bit1 = Caps Lock，与 Windows 侧语义一致
  NysrfResp resp{};
  m_impl->eng.OnKey(req, &resp);
  r = FromResp(resp);
  m_impl->english = m_impl->eng.english;
  return r;
}

NysrfResult NysrfEngine::Special(int vk) {
  NysrfResult r;
  if (!m_impl->loaded) return r;
  NysrfKeyReq req{};
  req.vkey = (UINT)vk;
  req.down = 1;
  NysrfResp resp{};
  m_impl->eng.OnKey(req, &resp);
  return FromResp(resp);
}

void NysrfEngine::ToggleEnglish() {
  m_impl->english = !m_impl->english;
  m_impl->eng.english = m_impl->english;
  m_impl->eng.Reset();
  SaveConfig();
}

bool NysrfEngine::English() const { return m_impl->english; }

void NysrfEngine::Reset() { m_impl->eng.Reset(); }
