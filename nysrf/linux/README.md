# nysrf 拼音输入法 —— Linux 移植说明

## 现状

Windows 版是 **TSF 输入法**（`nysrf.dll` TIP + `nysrf_server.exe` 引擎 + Win32 自绘候选窗），
整体约 9000 行，其中 **约 5000 行是 Win32/TSF/窗口层**，无法在 Linux 直接运行。

Linux 版按 **fcitx5 引擎 + GTK3 候选窗** 重做框架层，**复用引擎核心与全部数据**。

## 可复用的部分（不用重写）

| 模块 | 文件 | 说明 |
|---|---|---|
| 词库 | `server/dict.cpp` | 只有 1 处 WinAPI，加个 shim 即可 |
| 二元模型 | `server/bigram.cpp` | 纯算法 |
| 双拼 | `server/shuangpin.cpp` | 纯算法 |
| 切分/打分 | `server/engine.cpp` | 3198 行，23 处 WinAPI（文件读写/编码转换），换成 POSIX 后可用 |
| 数据 | `data/*.bin`, `data/*.txt` | **二进制格式完全一致，直接复用** |
| 主题 | `themes/*.theme` | INI 文本，Linux 侧解析同一格式 |

## 需要重写的部分

| Windows | Linux 对应 |
|---|---|
| `C:\Windows\System32\nysrf.dll`（TSF TIP） | fcitx5 `InputMethodEngineV2` 插件 |
| `nysrf_server.exe` + 命名管道 `\\.\pipe\nysrf-ipc` | 插件与 core 同进程，进程内直接调用 |
| `candwindow.cpp`（D2D 自绘分层窗口） | GTK3 候选窗（`linux/src/gtk/candidate.cpp`） |
| `settings.cpp`（D2D 设置界面） | GTK3 设置对话框 |
| 注册表 `HKCU\Software\nysrf` | `~/.config/nysrf/nysrf.conf`（INI） |
| 托盘图标 + 消息循环 | fcitx5 原生菜单 |

## 目录结构

```
linux/
  CMakeLists.txt              构建入口（core / fcitx5 插件 / GTK 候选窗 / CLI）
  src/
    posix_compat.h/.cpp       WinAPI -> POSIX 兼容层
    nysrf_engine.h/.cpp       引擎门面（供插件与 CLI 调用）
    nysrf_cli.cpp             命令行验证工具（不依赖 fcitx5）
    fcitx5/nysrf_engine.cpp   fcitx5 插件
    gtk/candidate.cpp         GTK3 候选窗
  packaging/
    nysrf.spec                RPM spec
    build-rpm.sh              一键出 RPM
    nysrf.conf                fcitx5 addon 配置
    nysrf-addon.conf
    nysrf.desktop             输入法描述
```

## 构建（Linux 上）

```sh
sudo dnf install -y rpm-build gcc-c++ cmake pkgconf-pkg-config fcitx5-devel gtk3-devel
cd linux
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
./build/nysrf-cli nihao          # 先用命令行验证引擎
```

## 出 RPM

```sh
./linux/packaging/build-rpm.sh --tarball
sudo rpm -Uvh ~/rpmbuild/RPMS/x86_64/nysrf-*.rpm
fcitx5-remote -r
fcitx5-configtool                # 添加「nysrf 拼音」
```

## 迁移路线（建议顺序）

1. **posix_compat** —— 把 `_wfopen`/`MultiByteToWideChar`/`GetTickCount`/`RegGet*` 换成 POSIX，让 `nysrf-core` 在 Linux 编过
2. **nysrf-cli** —— 命令行可查词，验证 `dict.bin`/`extra.txt` 能正确加载（基准用例可直接复用）
3. **fcitx5 插件** —— 按键 → 组合串 → 候选列表，先出候选不画窗（fcitx5 自带候选渲染）
4. **GTK 候选窗** —— 换成自绘皮肤（解析 `.theme`，复用 Windows 版配色规则）
5. **设置界面** —— GTK3 重做，读同一份 `~/.config/nysrf/nysrf.conf`

> 第 1、2 步完成后就能验证引擎在 Linux 上行为与 Windows 一致（跑同一套基准）。
> 第 3 步完成后输入法已经可用（候选由 fcitx5 画）。
> 第 4、5 步是体验对齐。
