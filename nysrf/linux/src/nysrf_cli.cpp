// nysrf_cli.cpp —— 命令行验证工具（不依赖 fcitx5 / GTK）
//
// 用途：在没有图形环境的机器上验证引擎核心是否正常加载词库、切分与排序是否
//       与 Windows 版一致。可以拿同一套基准用例直接跑。
//
// 用法：
//   nysrf-cli                          # 交互模式：输入拼音回车看候选
//   nysrf-cli nihao                    # 查一次就退出
//   nysrf-cli --data /usr/share/nysrf nihao
//   nysrf-cli --bench tests/cases.txt  # 批量：每行 "拼音<TAB>期望首选"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "nysrf_engine.h"
#include "posix_compat.h"

namespace {

std::string FindDataDir(int argc, char** argv) {
  for (int i = 1; i < argc - 1; ++i)
    if (strcmp(argv[i], "--data") == 0) return argv[i + 1];
  // 常见位置
  const char* cands[] = {"/usr/share/nysrf", "/usr/local/share/nysrf", "./data", "../data"};
  for (const char* c : cands) {
    char p[512];
    snprintf(p, sizeof(p), "%s/dict.bin", c);
    if (FILE* f = fopen(p, "rb")) { fclose(f); return c; }
  }
  return "/usr/share/nysrf";
}

void PrintResult(const NysrfResult& r) {
  if (!r.commit.empty())
    printf("  上屏: %s\n", NysrfToUtf8(r.commit).c_str());
  if (!r.composing) {
    if (r.commit.empty()) printf("  （无组合）\n");
    return;
  }
  printf("  组合: %s", NysrfToUtf8(r.comp).c_str());
  if (r.pageCount > 1) printf("   [%d/%d]", r.pageIndex + 1, r.pageCount);
  printf("\n");
  for (size_t i = 0; i < r.cands.size(); ++i) {
    printf("   %zu. %-12s %s\n", i + 1, NysrfToUtf8(r.cands[i].text).c_str(),
           NysrfToUtf8(r.cands[i].comment).c_str());
  }
}

int RunBench(NysrfEngine& eng, const char* file) {
  FILE* f = fopen(file, "rb");
  if (!f) { fprintf(stderr, "打不开 %s\n", file); return 2; }
  int total = 0, ok = 0;
  char line[512];
  while (fgets(line, sizeof(line), f)) {
    char* tab = strchr(line, '\t');
    if (!tab) continue;
    *tab = 0;
    std::string py = line;
    std::string want = tab + 1;
    while (!want.empty() && (want.back() == '\n' || want.back() == '\r')) want.pop_back();
    if (py.empty() || want.empty() || py[0] == '#') continue;
    eng.Reset();
    NysrfResult r;
    for (char c : py) r = eng.Key(c, false, false, false, false);
    ++total;
    const bool hit = !r.cands.empty() && NysrfToUtf8(r.cands[0].text) == want;
    if (hit) ++ok;
    else printf("  FAIL %-16s 期望=%s 实际=%s\n", py.c_str(), want.c_str(),
                r.cands.empty() ? "(空)" : NysrfToUtf8(r.cands[0].text).c_str());
  }
  fclose(f);
  printf("\n通过 %d / %d  (%.0f%%)\n", ok, total, total ? ok * 100.0 / total : 0.0);
  return ok == total ? 0 : 1;
}

}  // namespace

int main(int argc, char** argv) {
  const std::string dataDir = FindDataDir(argc, argv);
  NysrfEngine eng;
  if (!eng.Load(dataDir)) {
    fprintf(stderr, "加载词库失败：%s\n（需要 dict.bin / extra.txt / charfreq.txt / bigram.bin）\n",
            dataDir.c_str());
    return 2;
  }
  printf("nysrf 拼音输入法 —— CLI  (%s)\n", dataDir.c_str());

  // --bench
  for (int i = 1; i < argc - 1; ++i)
    if (strcmp(argv[i], "--bench") == 0) return RunBench(eng, argv[i + 1]);

  // 单次查询：最后一个非选项参数
  std::string one;
  for (int i = 1; i < argc; ++i) {
    if (strcmp(argv[i], "--data") == 0) { ++i; continue; }
    if (argv[i][0] != '-') one = argv[i];
  }
  if (!one.empty()) {
    NysrfResult r;
    for (char c : one) r = eng.Key(c, false, false, false, false);
    PrintResult(r);
    return 0;
  }

  // 交互模式
  printf("输入拼音回车查看候选；空行退出；:en 切中英；:esc 清空\n");
  char buf[256];
  while (fgets(buf, sizeof(buf), stdin)) {
    std::string s = buf;
    while (!s.empty() && (s.back() == '\n' || s.back() == '\r')) s.pop_back();
    if (s.empty()) break;
    if (s == ":en") { eng.ToggleEnglish(); printf("  英文=%d\n", (int)eng.English()); continue; }
    if (s == ":esc") { eng.Reset(); printf("  已清空\n"); continue; }
    NysrfResult r;
    for (char c : s) r = eng.Key(c, false, false, false, false);
    PrintResult(r);
  }
  return 0;
}
