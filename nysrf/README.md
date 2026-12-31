# nysrf

Windows 拼音输入法，当前版本 **2.1.108**。基于 TSF 接入系统，候选与上屏走编辑会话，不注入按键。64 位与 32 位程序共用同一套输入法档案。

安装包：`dist/nysrf-2.1.108-setup.exe`。装好后按 `Win+Space` 选择 **nysrf 拼音**。

## 组成

```
nysrf.dll  ──命名管道 \\.\pipe\nysrf-ipc──▶  nysrf_server.exe
TSF 文本服务                              引擎、候选窗、状态栏、设置
```

| 目录 | 内容 |
|---|---|
| `ime/` | 64 位 TSF：注册、按键、组合、管道客户端 |
| `ime32/` | 32 位 TSF。32 位程序只读 `WOW6432Node`，缺了这一半会留下打不开的输入法条目 |
| `server/` | 引擎与界面。切分、整句、候选、学习、动态候选已拆成独立源文件 |
| `data/` | 词库、字频、简繁、英文词、补充词 |
| `themes/` | 103 套皮肤，默认 `05-qingzhu` |
| `linux/` | fcitx5 移植，复用 `server/` 里的引擎 |
| `docs/` | 安装数据、主题、动态候选、长句评估 |
| `tests/` | 管道回归 |

引擎源文件：

| 文件 | 作用 |
|---|---|
| `engine.cpp` | 加载、按键入口、会话 |
| `engine_segment.cpp` | 切分、词组拼接 |
| `engine_sentence.cpp` | 整句打分 |
| `engine_cand.cpp` | 候选、纠错、简拼 |
| `engine_dynamic.cpp` | 日期、单位、农历等动态候选 |
| `engine_learn.cpp` | 自学习与落盘 |
| `dict.cpp` | 词库索引与简体缓存 |

## 安装与构建

日常安装用安装包。需要自己编译时：

```bat
build.bat
```

`build.bat` 必须保持纯 ASCII。它同时编出：

| 架构 | 产物 |
|---|---|
| x64 | `build\Release\nysrf.dll`、`nysrf_server.exe` |
| x86 | `build32\Release\nysrf.dll` |

打包：

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File tools\package-exe.ps1
```

版本号写在 `tools\version.txt`，未指定版本时自动把补丁号加一。

DLL 被正在使用的程序锁住时，覆盖磁盘文件不会改变已经加载的代码。`tools\reload-ime.ps1` 按进程启动时间和 DLL 时间判断谁还在跑旧版本。

开发期注册也可以用 `tools\register.bat`。32 位半边用：

```bat
C:\Windows\SysWOW64\regsvr32.exe build32\Release\nysrf.dll
```

## 输入

| 按键 | 作用 |
|---|---|
| 字母 | 组合，候选窗跟随光标 |
| `'` | 音节分隔，例如 `xi'an` |
| 空格、回车、数字 1–9 | 上屏选中项或第 N 个候选 |
| `←` `→` `Home` `End` | 在拼音串里移动光标，后续字母插在光标处 |
| `Backspace` / `Delete` | 删光标前 / 后一个字符 |
| `↑` `↓` | 移动选中项，到页边自动翻页 |
| `-` `=` / `PageUp` `PageDown` | 翻页 |
| `Shift` 单独按下 | 中英切换 |
| `Shift+Enter` | 原样上屏已输入的拼音 |

中文模式下标点输出全角。组合中的 `'`、`-`、`=` 仍是分隔符和翻页键。成对引号 `'` 与 `Shift+'` 交替输出左右引号。

英文联想默认关闭。托盘菜单「英文联想」或 `HKCU\Software\nysrf\EnSuggest` 打开后，英文模式按词频给出前缀候选。

启动后会向 GitHub 查询最新 Release。托盘菜单「检查更新」可立即再查一次；「自动检查更新」默认开启，结果写在设置的「英文联想」页。发现新版本时弹出托盘通知，点击后打开下载页。

## 数据

| 文件 | 作用 |
|---|---|
| `dict.bin` | 拼音词库，约 16.2 万词 |
| `charfreq.txt` | 单字字频 |
| `bigram.bin` | 词间搭配 |
| `extra.txt` | 手工补词，格式 `词<TAB>拼音(空格分隔)<TAB>词频` |
| `userwords.txt` | 用户采纳的新词，写在 `%APPDATA%\nysrf` |
| `enwords.txt` | 英文联想词表 |
| `t2s.txt` / `t2s_phrases.txt` | 繁转简。先按词组最长匹配，再逐字 |

用户设置在 `HKCU\Software\nysrf`，学习数据在 `%APPDATA%\nysrf`。覆盖安装不改这两处。细节见 [`docs/安装与数据说明.md`](docs/安装与数据说明.md)。

## 外观

皮肤是 `themes\*.theme`。托盘菜单可以换肤，也可以改选中高亮：淡色底、实色底、描边、下划线。手动选择写在 `SelectStyle`，优先于主题文件。主题字段见 [`docs/主题开发说明.md`](docs/主题开发说明.md)。

## 回归

改引擎后跑 `docs/README.md` 里的套件。管道脚本连的是当前正在运行的 `nysrf_server`。

| 套件 | 命令 | 文档基线 |
|---|---|---|
| 端到端 | `python tests\e2e_pipe.py` | ALL PASS |
| 常用词 | `python tests\bench\bench-basic-118.py` | 118/118 |
| 难例 | `python tests\bench\bench-hard-61.py` | ≥ 60/61 |
| 长句 | `python tests\bench\bench-long-40.py` | 首选 32/40，前三 34/40 |
| 动态候选 | `python tests\bench\bench-dynamic.py` | 34/34 |

动态候选的类别和加一项的步骤见 [`docs/动态候选清单.md`](docs/动态候选清单.md)。整句打分的取舍见 [`docs/长句整句-评估方案.md`](docs/长句整句-评估方案.md)。
