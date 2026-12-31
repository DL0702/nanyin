# nysrf 拼音输入法 —— 文档索引

> 一个自研中文输入法：**TSF TIP DLL（`nysrf.dll`）+ 独立引擎进程（`nysrf_server.exe`）**，
> 两者通过命名管道 `\\.\pipe\nysrf-ipc` 通信。
> 引擎是"大脑"：查词、排序、整句、动态候选、用户学习都在这里。

---

## 一、文档地图

| 文档 | 讲什么 | 什么时候看 |
|---|---|---|
| [`安装与数据说明.md`](安装与数据说明.md) | 数据放在哪（`HKCU` / `%APPDATA%` / `%ProgramFiles%`）、**升级保留什么、卸载删什么**、安装卸载流程、六个坑 | 改安装/卸载、排查"设置或记忆丢了" |
| [`主题开发说明.md`](主题开发说明.md) | `.theme` 格式：四个段 22 个字段、颜色与背景写法、完整模板、用户主题目录 | 做主题、改候选窗外观 |
| [`动态候选清单.md`](动态候选清单.md) | **22 类**动态候选（日期/单位/元素/进制…）的触发词与示例、**加一类的四步模板**、六个踩坑 | 加/改动态候选 |
| [`长句整句-评估方案.md`](长句整句-评估方案.md) | 长句整句质量的现状/根因/方案对比/**已证伪的路线**/实测数据 | 改整句打分或 bigram |

---

## 二、代码结构（改了东西该看哪）

| 路径 | 作用 |
|---|---|
| `server\engine.cpp` | **引擎主体**：切分、候选生成、整句 DP、**全部动态候选**、用户学习（`Learn`） |
| `server\dict.cpp` / `dict.h` | 词典（`data\dict.bin`，NYD1 格式）加载与查询 |
| `server\bigram.cpp` | 词级 bigram（`data\bigram.bin` + 用户 bigram） |
| `server\units.h` | 单位换算表（公制 + 市制 + 时间） |
| `server\numcn.h` | 中文数字 / 大写金额 |
| `server\lunar.h` + `lunar_data.h` | 农历 / 节气 |
| `server\theme.cpp` / `theme.h` | `.theme` 解析与配色 |
| `server\settings.cpp` | **属性设置页**（外观页：布局 / 皮肤卡片 / 选中高亮 / 预览） |
| `server\candwindow.cpp` | **候选窗**（含换肤预览 `UiShowDemo`） |
| `server\main.cpp` | 进程入口、托盘菜单、主题枚举（`ScanThemes` / `ThemePath`） |
| `server\pipe_server.cpp` | 管道服务端 |
| `ime\` / `ime32\` | TSF TIP（64/32 位 DLL） |
| `tools\` | 构建/打包/转换脚本（见下） |
| `install\` | 安装与卸载脚本 |

---

## 三、基线与回归套件（**改动后必须全跑**）

### 红线（任一不满足即回退）

| 套件 | 命令 | 当前基线 |
|---|---|---|
| 端到端 + 单元 | `python tests\e2e_pipe.py` | **ALL PASS** |
| 常用词首选 | `python tests\bench\bench-basic-118.py` | **118 / 118** |
| 难例（3–4 音节） | `python tests\bench\bench-hard-61.py` | **60 / 61** |
| 长句整句 | `python tests\bench\bench-long-40.py` | 句级 **32 / 40 = 80%**、前三 34/40 = 85% |
| **动态候选** | `python tests\bench\bench-dynamic.py` | **34 / 34 = 100%** |

### 诊断/分析类（不设门槛，用来定位问题）

| 脚本 | 用途 |
|---|---|
| `tests\bench\bench-deep.py` | 简拼 / 纠错等分项 |
| `tests\bench\audit-dict.py` | 词库覆盖审计 |
| `tests\bench\diagnose-segmentation.py` | 切分诊断 |

> **跑之前先确认引擎在跑**（`Get-Process nysrf_server`）—— 否则会报 `找不到命名管道`。
> 连续跑多个套件时偶尔会遇到管道竞争（紧跟探针之后跑会 `FileNotFoundError`），
> 隔一两秒或分开跑即可。

---

## 四、构建 / 部署 / 打包

```powershell
# 1) 构建（ASCII-only 的 build.bat；失败时不要部署！）
cmd /c build.bat

# 2) 部署：引擎与数据必须同步到两处（否则改动不生效）
Copy-Item build\Release\nysrf_server.exe "$env:ProgramFiles\nysrf\" -Force   # 需管理员
Copy-Item data\extra.txt              "$env:ProgramFiles\nysrf\" -Force      # 改了数据才需要
Copy-Item data\extra.txt               build\Release\ -Force

# 3) 重启引擎
Get-Process nysrf_server | Stop-Process -Force; Start-Process "$env:ProgramFiles\nysrf\nysrf_server.exe"

# 4) 打包安装包（改了引擎/脚本**必须**重打，否则 dist 里还是旧版）
powershell -NoProfile -ExecutionPolicy Bypass -File tools\package-exe.ps1
#   -> dist\nysrf-<版本>-setup.exe（内部 iexpress 自解压 + payload.zip）
```

> **三条纪律**：① build 失败**绝不部署**（曾把安装目录引擎改名弄坏两次）；
> ② 数据改动要**同步两个目录 + 重启**；③ 提交前用 `git show HEAD:<file> | grep <特征>` 复核真的进库。

### `tools\` 里的脚本

| 脚本 | 用途 |
|---|---|
| `build-dict-freq.py` | 用 jieba 词频校正 `data\dict.bin` 的词频（同时是 **NYD1 格式的参考解析器**）|
| `build-bigram.py` | 用 jieba 对 `data\corpus\` 分词，统计相邻词对 → `data\bigram.bin` |
| `convert-rime-ice.py` | 从 rime-ice 词库生成**差集**补充词表（只补词典没有的词，词频下压）|
| `build-enwords.py` | 生成英文词表 |
| `package-exe.ps1` | 打包安装包 |
| `install_skins.py` | 为插画皮肤生成 `subjBox` 等参数 |
| `set-exe-icon.py` | 给 exe 换图标 |

---

## 五、调试手段（都很实用）

| 想查 | 怎么做 |
|---|---|
| 整句 DP 每段选了什么 | 设 `HKCU\Software\nysrf\SentLog=1` → 打长句 → 读 `%TEMP%\nysrf-sent.log`（逐段候选/分值/选中项/结果）；查完设回 `0` |
| 某个候选是哪条路径产的 | 用管道查询时读候选的 **comment 字段**（`<SENT>` / `<JP>` / `<EXACT>` / `<TAIL>` 等）|
| 怀疑"分支没执行/没产出" | 在分支里临时 `v.push_back(L"DBG[" + x + L"]")`，**一次查询**就能看出分支有没有进、变量是什么 |
| 候选到底存不存在 | 响应偏移 **1080** 是 `candTotal`（全部候选数）；本页数量在偏移 12。只有 9 而 candTotal 也是 9 ⇒ 你的候选根本没进 `all` |
| 引擎读哪个数据目录 | 只读资源 = exe 所在目录；用户数据 = `%APPDATA%\nysrf` |
| 主题为什么没生效 | 看 `HKCU\Software\nysrf\theme`；同名主题在用户目录会覆盖官方的 |

### 管道探针协议（`\\.\pipe\nysrf-ipc`）

```
请求：12 字节头 {magic=0x4E595331, type, len} + 28 字节 NysrfKeyReq {vkey, scan, down, shift, ctrl, alt, caretRect[4]}
      type: 1=按键  2=查询  3=取消  4=激活
响应：12 字节头 + 1092 字节体
      eat@0 composing@4 english@8 candCount@12 commit@16 comp@144 cand[9]@280(每条 88B: text[24]+comment[20])
      pageIndex@1072 pageCount@1076 candTotal@1080 selCand@1084 passThrough@1088
```

> ⚠️ **探针里只发字母键**！发数字键（`VK_0..VK_9`）会让**引擎进程直接退出**、管道消失。
> 要表达数字就用**拼音数字**（`ling/yi/er/…`）。
> ⚠️ **查动态候选一律打印全部 9 个**，只看末 N 位会误判成"没触发"。

---

## 六、踩过的坑（按类别，都是真事）

### C++ / 逻辑

1. **`wstring::compare(pos, N, 字面量)` 的 N 必须等于字面量长度** —— 否则只有被比较串长度恰好等于 N 时才碰巧相等，
   既会造成 `substr` 越界崩溃、又会让功能完全不生效（同一个 bug 同时表现为"崩"和"没反应"）。
2. **解析拼音数字要按 `mul`（十/百/千/万）累加**，并限制音节长度 —— `CnNumSyllable` 会把多音节整串吃下却只回 `dig=0`。
3. 多音节关键词一律**按 `raw` 紧凑拼音匹配**（切分可能把 `dian` 拆成 `di|an`），别依赖音节日序列。

### 工程 / 协作

4. **`Program Files` 普通用户不可写** —— 引擎的用户数据（学习、主题）必须写 `%APPDATA%\nysrf`；
   引擎写自己目录的设计在正式安装后一定静默失败。
5. **并发改同一个文件**：`edit` 会报 `file changed since it was read` —— 改用**脚本按唯一长锚点整块替换**
   （脚本写盘不受版本守卫限制），并在提交后用 `git show HEAD:<file> | grep` 复核。
6. **`edit` 报 `matched N times` / `not found` 就是没改成功** —— 换锚点或用正则重试，别以为改了。
7. **改完引擎必须重打包** `tools\package-exe.ps1`，否则 `dist` 里的 `setup.exe` 还是旧版。
8. 文本替换的锚点要**连外层调用一起取** —— 只取参数片段会把外层调用一起吞掉（曾导致编译报 `C2451`）。

### UI

9. `settings.cpp` 的 `Text(...)` helper **不换行也不裁剪** —— 用户可控长度的文本放进固定矩形必须自己截断。
10. 预览面板是"mini 复刻"，**新增任何外观开关都要检查预览是否同步**（布局、序号样式、配色、主题名…）。

---

## 七、当前状态（截至最近一次验证）

```
构建/引擎     : build OK · 引擎运行中
红线          : e2e ALL PASS · 118/118 · 难例 60/61 · 长句 32/40(80%) · 动态 34/34
动态候选      : 22 类（日期/时间/星期/今天/数数/单位/农历/节气/算式/金额/常量/折扣/百分数/
                分数/日期推算/星期推算/时间推算/单字补页/生肖时辰/元素/星座/罗马数字/进制转换）
用户学习      : %APPDATA%\nysrf（选中即学、重启不丢、越用越准）
用户主题      : %APPDATA%\nysrf\themes（与官方分开、同名优先）
安装/卸载     : 升级保留设置与记忆；卸载默认保留、可询问一并清除
```
