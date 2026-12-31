// gtk/candidate.cpp —— GTK3 候选窗（替代 Windows 的 D2D 自绘分层窗口）
//
// 设计目标：与 Windows 版视觉一致 —— 同样读 themes/*.theme 的配色键：
//   [candidate] font / size / firstSize / color / firstColor / numberColor / divider
//   [window]    bg / border / radius / shadow
//
// 与 fcitx5 的关系：插件把候选数据推给本模块，本模块负责画。
// 若宿主已自带候选渲染（fcitx5 的 ClassicUI），可不加载本模块（CMake 里开关）。
#include <gtk/gtk.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <unordered_map>
#include <vector>

#include "posix_compat.h"

namespace {

struct Theme {
  std::string bg1 = "#ffffff", bg2 = "#ffffff", border = "#d0d4dc";
  std::string color = "#3d3d3d", firstColor = "#2e7bf6", numberColor = "#8c8c8c";
  int radius = 10;
  int size = 14, firstSize = 16;
  bool shadow = true;
};

// 极简 INI 解析：只认 [section] 与 key=value
Theme LoadTheme(const std::string& path) {
  Theme t;
  FILE* f = fopen(path.c_str(), "rb");
  if (!f) return t;
  char line[512];
  std::string sec;
  while (fgets(line, sizeof(line), f)) {
    std::string s = line;
    while (!s.empty() && (s.back() == '\n' || s.back() == '\r' || s.back() == ' ')) s.pop_back();
    if (s.empty() || s[0] == '#' || s[0] == ';') continue;
    if (s[0] == '[') { sec = s.substr(1, s.find(']') - 1); continue; }
    const size_t eq = s.find('=');
    if (eq == std::string::npos) continue;
    const std::string k = s.substr(0, eq), v = s.substr(eq + 1);
    if (sec == "window") {
      if (k == "border") t.border = v;
      else if (k == "radius") t.radius = atoi(v.c_str());
      else if (k == "shadow") t.shadow = (v != "0");
      else if (k == "bg" && v.rfind("gradient(", 0) == 0) {
        const size_t c1 = v.find('(') + 1, c2 = v.find(',');
        if (c2 > c1) { t.bg1 = v.substr(c1, c2 - c1); t.bg2 = t.bg1; }
      }
    } else if (sec == "candidate") {
      if (k == "color") t.color = v;
      else if (k == "firstColor") t.firstColor = v;
      else if (k == "numberColor") t.numberColor = v;
      else if (k == "size") t.size = atoi(v.c_str());
      else if (k == "firstSize") t.firstSize = atoi(v.c_str());
    }
  }
  fclose(f);
  return t;
}

std::string Field(const char* path, const char* key) {
  FILE* f = fopen(path, "rb");
  if (!f) return {};
  char line[512];
  std::string out;
  const std::string want = std::string(key) + "=";
  while (fgets(line, sizeof(line), f)) {
    std::string s = line;
    if (s.rfind(want, 0) == 0) {
      out = s.substr(want.size());
      while (!out.empty() && (out.back() == '\n' || out.back() == '\r')) out.pop_back();
      break;
    }
  }
  fclose(f);
  return out;
}

}  // namespace

// ---------------- 对外接口（fcitx5 插件通过 gtk 层调用）----------------
extern "C" {

struct NysrfGtkCand {
  GtkWidget* window = nullptr;
  GtkWidget* box = nullptr;
  GtkWidget* provider_css = nullptr;
  Theme theme;
  bool inited = false;
};

static NysrfGtkCand* g_cand = nullptr;

// 初始化：读当前主题（~/.config/nysrf/nysrf.conf 的 theme=，默认 themes/01-classic-blue.theme）
void nysrf_gtk_cand_init(const char* dataDir, const char* themeFile) {
  if (g_cand) return;
  if (!gtk_init_check(nullptr, nullptr)) return;
  g_cand = new NysrfGtkCand();

  std::string themePath;
  if (themeFile && *themeFile) themePath = themeFile;
  else {
    const char* home = getenv("HOME");
    std::string conf = std::string(home ? home : ".") + "/.config/nysrf/nysrf.conf";
    const std::string t = Field(conf.c_str(), "theme");
    char buf[512];
    snprintf(buf, sizeof(buf), "%s/themes/%s.theme", dataDir,
             t.empty() ? "01-classic-blue" : t.c_str());
    themePath = buf;
  }
  g_cand->theme = LoadTheme(themePath);

  g_cand->window = gtk_window_new(GTK_WINDOW_POPUP);
  gtk_window_set_decorated(GTK_WINDOW(g_cand->window), FALSE);
  gtk_window_set_skip_taskbar_hint(GTK_WINDOW(g_cand->window), TRUE);
  gtk_window_set_skip_pager_hint(GTK_WINDOW(g_cand->window), TRUE);
  gtk_window_set_accept_focus(GTK_WINDOW(g_cand->window), FALSE);
  gtk_window_set_type_hint(GTK_WINDOW(g_cand->window), GDK_WINDOW_TYPE_HINT_POPUP_MENU);
  gtk_widget_set_app_paintable(g_cand->window, TRUE);

  g_cand->box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
  gtk_container_set_border_width(GTK_CONTAINER(g_cand->box), 6);
  gtk_container_add(GTK_CONTAINER(g_cand->window), g_cand->box);

  // 用 CSS 复刻主题配色
  char css[1024];
  snprintf(css, sizeof(css),
           "window { background: %s; border: 1px solid %s; border-radius: %dpx; }"
           " label { font-size: %dpx; color: %s; }"
           " label.nysrf-first { font-size: %dpx; color: %s; font-weight: bold; }"
           " label.nysrf-num { color: %s; }",
           g_cand->theme.bg1.c_str(), g_cand->theme.border.c_str(), g_cand->theme.radius,
           g_cand->theme.size, g_cand->theme.color.c_str(), g_cand->theme.firstSize,
           g_cand->theme.firstColor.c_str(), g_cand->theme.numberColor.c_str());
  GtkCssProvider* prov = gtk_css_provider_new();
  gtk_css_provider_load_from_data(prov, css, -1, nullptr);
  gtk_style_context_add_provider_for_screen(
      gdk_screen_get_default(), GTK_STYLE_PROVIDER(prov), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
  g_cand->inited = true;
}

// 显示候选：texts 为候选数组，n 为数量，sel 为选中下标
void nysrf_gtk_cand_show(const char* const* texts, int n, int sel, int x, int y) {
  if (!g_cand || !g_cand->inited || n <= 0) return;
  GList* kids = gtk_container_get_children(GTK_CONTAINER(g_cand->box));
  for (GList* it = kids; it; it = it->next) gtk_widget_destroy(GTK_WIDGET(it->data));
  g_list_free(kids);

  for (int i = 0; i < n; ++i) {
    char buf[256];
    snprintf(buf, sizeof(buf), "%d. %s", i + 1, texts[i]);
    GtkWidget* lab = gtk_label_new(buf);
    gtk_label_set_xalign(GTK_LABEL(lab), 0.0f);
    gtk_style_context_add_class(gtk_widget_get_style_context(lab),
                               (i == 0) ? "nysrf-first" : "nysrf-item");
    gtk_box_pack_start(GTK_BOX(g_cand->box), lab, FALSE, FALSE, 0);
  }
  gtk_widget_show_all(g_cand->window);
  gtk_window_move(GTK_WINDOW(g_cand->window), x, y);
}

void nysrf_gtk_cand_hide() {
  if (g_cand && g_cand->window) gtk_widget_hide(g_cand->window);
}

void nysrf_gtk_cand_destroy() {
  if (!g_cand) return;
  if (g_cand->window) gtk_widget_destroy(g_cand->window);
  delete g_cand;
  g_cand = nullptr;
}

}  // extern "C"
