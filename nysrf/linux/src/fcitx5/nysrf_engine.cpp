// fcitx5/nysrf_engine.cpp —— fcitx5 输入法引擎插件
//
// 与 Windows 版的对应关系：
//   Windows TSF TIP 的 OnTestKeyDown/OnKeyDown  -> 这里的 keyEvent()
//   Windows 命名管道 + 引擎                      -> 同进程直接调 NysrfEngine
//   Windows 自绘候选窗                           -> fcitx5 CandidateList（先自带渲染，
//                                                  写 GTK 候选窗后再换成自绘）
//
// 编译：依赖 fcitx5core / fcitx5utils；产物 nysrf-fcitx5.so 装到 <libdir>/fcitx5/
#include <fcitx-utils/event.h>
#include <fcitx-utils/utf8.h>
#include <fcitx/addonfactory.h>
#include <fcitx/addonmanager.h>
#include <fcitx/candidatelist.h>
#include <fcitx/inputcontext.h>
#include <fcitx/inputmethodengine.h>
#include <fcitx/inputmethodentry.h>
#include <fcitx/inputpanel.h>
#include <fcitx/instance.h>
#include <fcitx/text.h>

#include <memory>
#include <string>

#include "nysrf_engine.h"
#include "posix_compat.h"

namespace {

// fcitx5 按键 -> 引擎用的 ASCII 字母/数字
char KeyToChar(const fcitx::Key& key) {
  const uint32_t sym = key.sym();
  if (sym >= FcitxKey_a && sym <= FcitxKey_z) return (char)('a' + (sym - FcitxKey_a));
  if (sym >= FcitxKey_A && sym <= FcitxKey_Z) return (char)('A' + (sym - FcitxKey_A));
  if (sym >= FcitxKey_0 && sym <= FcitxKey_9) return (char)('0' + (sym - FcitxKey_0));
  switch (sym) {
    case FcitxKey_space: return ' ';
    case FcitxKey_apostrophe: return '\'';
    default: return 0;
  }
}

int KeyToVk(const fcitx::Key& key) {
  switch (key.sym()) {
    case FcitxKey_BackSpace: return NVK_BACK;
    case FcitxKey_Return:
    case FcitxKey_KP_Enter: return NVK_RETURN;
    case FcitxKey_Escape: return NVK_ESCAPE;
    case FcitxKey_space: return NVK_SPACE;
    case FcitxKey_Left: return NVK_LEFT;
    case FcitxKey_Right: return NVK_RIGHT;
    case FcitxKey_Up: return NVK_UP;
    case FcitxKey_Down: return NVK_DOWN;
    case FcitxKey_Prior: return NVK_PRIOR;
    case FcitxKey_Next: return NVK_NEXT;
    default: return 0;
  }
}

}  // namespace

class NysrfInputMethod : public fcitx::InputMethodEngineV2 {
 public:
  explicit NysrfInputMethod(fcitx::Instance* instance) : instance_(instance) {
    engine_ = std::make_unique<NysrfEngine>();
    // 数据目录：优先 /usr/share/nysrf，其次仓库里的 data/
    const char* cands[] = {"/usr/share/nysrf", "/usr/local/share/nysrf", "data", "../data"};
    for (const char* c : cands) {
      std::string probe = std::string(c) + "/dict.bin";
      if (FILE* f = fopen(probe.c_str(), "rb")) {
        fclose(f);
        if (engine_->Load(c)) { loaded_ = true; break; }
      }
    }
    if (!loaded_) fcitx::debug << "nysrf: 词库加载失败，检查 /usr/share/nysrf/dict.bin";
  }

  void keyEvent(const fcitx::InputMethodEntry& /*entry*/, fcitx::KeyEvent& keyEvent) override {
    if (!loaded_) return;
    auto* ic = keyEvent.inputContext();
    if (keyEvent.isRelease()) {
      // 抬起：只用来收尾（Windows 侧 Shift 独击切中英也靠它）
      return;
    }
    const fcitx::Key key = keyEvent.key();

    // Shift 独击切中/英
    if (key.sym() == FcitxKey_Shift_L || key.sym() == FcitxKey_Shift_R) return;

    if (key.check(FcitxKey_space) && key.states().test(fcitx::KeyState::Shift)) {
      engine_->ToggleEnglish();
      keyEvent.filterAndAccept();
      return;
    }

    NysrfResult r;
    const char c = KeyToChar(key);
    if (c && c != ' ') {
      r = engine_->Key(c, key.states().test(fcitx::KeyState::Shift),
                       key.states().test(fcitx::KeyState::Ctrl),
                       key.states().test(fcitx::KeyState::Alt), CapsLockOn(ic));
    } else {
      const int vk = KeyToVk(key);
      if (!vk) return;
      // 组合中才拦截功能键，否则放行给应用
      if (!lastResult_.composing || vk == NVK_ESCAPE) return;
      r = engine_->Special(vk);
    }

    lastResult_ = r;
    if (!r.commit.empty())
      ic->commitString(NysrfToUtf8(r.commit));
    UpdatePanel(ic, r);
    keyEvent.filterAndAccept();
  }

  void activate(const fcitx::InputMethodEntry&, fcitx::InputContextEvent& event) override {
    engine_->Reset();
    lastResult_ = NysrfResult();
    event.inputContext()->inputPanel().reset();
  }

  void deactivate(const fcitx::InputMethodEntry&, fcitx::InputContextEvent& event) override {
    engine_->Reset();
    event.inputContext()->inputPanel().reset();
  }

  void reset(const fcitx::InputMethodEntry&, fcitx::InputContextEvent& event) override {
    engine_->Reset();
    event.inputContext()->inputPanel().reset();
  }

 private:
  // Caps Lock 在 fcitx5 里没有直接状态位，用 XKB 的 locked 状态近似
  static bool CapsLockOn(fcitx::InputContext* ic) {
    (void)ic;
    // fcitx5 未暴露 CapsLock 查询，这里默认关；如需严格支持，
    // 后续接 xkb_state_mod_name_is_active(..., XKB_MOD_NAME_CAPS)。
    return false;
  }

  void UpdatePanel(fcitx::InputContext* ic, const NysrfResult& r) {
    auto& panel = ic->inputPanel();
    if (!r.composing || r.cands.empty()) {
      panel.reset();
      return;
    }
    panel.setPreedit(fcitx::Text(NysrfToUtf8(r.comp)));

    auto list = std::make_unique<fcitx::CommonCandidateList>();
    list->setLayoutHint(fcitx::CandidateLayoutHint::Vertical);
    list->setPageSize(9);
    for (const auto& c : r.cands) {
      fcitx::Text label;
      label.append(NysrfToUtf8(c.text));
      if (!c.comment.empty()) label.append(" " + NysrfToUtf8(c.comment));
      list->append(std::make_unique<fcitx::SimpleCandidateWord>(label));
    }
    if (r.selCand >= 0 && r.selCand < (int)r.cands.size()) list->setGlobalCursorIndex(r.selCand);
    panel.setCandidateList(std::move(list));
  }

  fcitx::Instance* instance_ = nullptr;
  std::unique_ptr<NysrfEngine> engine_;
  NysrfResult lastResult_;
  bool loaded_ = false;
};

class NysrfEngineFactory : public fcitx::AddonFactory {
 public:
  fcitx::AddonInstance* create(fcitx::AddonManager* manager) override {
    FCITX_UNUSED(manager);
    return new NysrfInputMethod(manager->instance());
  }
};

FCITX_ADDON_FACTORY_V2(nysrf, NysrfEngineFactory)
