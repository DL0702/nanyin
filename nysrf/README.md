# nysrf — Windows 拼音输入法（TSF 真系统输入法）

对标搜狗输入法的 Windows 桌面拼音输入法，基于 TSF（Text Services Framework）实现，
不走键盘钩子/文本注入，管理员窗口同样可用。个人自用工具。

## 架构

```
┌────────────────────────────┐     命名管道 \\.\pipe\nysrf-ipc      ┌──────────────────────────┐
│ nysrf.dll（TSF 文本服务）   │ ──── 按键事件 / 组合串回复 ────────▶ │ nysrf_server.exe          │
│ · COM InprocServer         │ ◀──── commit / comp / cands ─────── │ · 引擎（切词/候选/自学习）│
│ · 注册进 CTF，随系统加载    │                                     │ · 候选窗 + 状态窗 (D2D)   │
│ · 编辑会话上屏（无注入）    │                                     │ · 托盘菜单 / 10 套皮肤    │
└────────────────────────────┘                                     └──────────────────────────┘
```

- `ime/` TSF 文本服务：`dllmain.cpp`（COM 工厂+注册入口）、`reg.cpp`（CTF TIP 档案注册）、
  `service.cpp`（键盘事件/编辑会话/组合管理）、`pipe_client.cpp`（管道客户端）。
- `server/` 引擎与 UI：`engine.cpp`（拼音切分+候选）、`candwindow.cpp`（Direct2D 渲染的候选窗/状态窗）、
  `theme.cpp`（.theme 主题解析）、`pipe_server.cpp`、`main.cpp`（托盘/配置/消息循环）。
- `themes/` 10 套皮肤（01 经典蓝 … 10 幻彩霓虹），默认 `05-qingzhu`（青竹），托盘菜单随时切换。

## 构建

依赖：VS BuildTools（含 VC 工具集 + Windows SDK）+ CMake（BuildTools 自带）。

```bat
build.bat
```

一次构建同时产出两个架构：

| 架构 | 产物 | 用途 |
|---|---|---|
| x64 | `build\Release\nysrf.dll`、`build\Release\nysrf_server.exe` | 64 位 TSF TIP + 引擎 + 测试工具 |
| x86 | `build32\Release\nysrf.dll` | 32 位 TSF TIP（见下） |

> **为什么需要 x86**：32 位程序只读 `HKLM\SOFTWARE\WOW6432Node\...\CTF\TIP`，需要一份 32 位的
> `InprocServer32`。缺了它，输入法列表里会出现一个永远加载不了的 "nysrf" 死档。
> 两个架构共用同一个 CLSID / 档案 GUID，只是分别注入注册表的两半（同 Weasel / 搜狗的做法）。
>
> `build.bat` 已处理"`nysrf.dll` 被已打开的程序占用导致链接失败"：构建前先把旧 DLL 改名腾出
> 文件名（Windows 允许重命名已加载的 DLL），构建后清理没被占用的残留副本。
> **该脚本必须保持纯 ASCII**——cmd.exe 按 OEM 代码页读 .bat，中文注释会破坏批处理语法。

### ⚠ 重建 DLL 之后必须重启宿主程序（否则改的代码根本没在跑）

TSF 的 DLL 是**加载进每一个用它输入的程序**里的（`explorer.exe`、编辑器、聊天软件…）。
Windows 把映像映射进内存，**覆盖磁盘上的文件不会改变那些进程里正在跑的代码** ——
所以只 `build.bat` 是不够的，宿主进程必须重启才会加载新 DLL。

这个坑真实踩过：按键接管的修复已提交并重建，但 `explorer.exe` 仍在跑修复前的 DLL，
于是在资源管理器里改文件名时 `Delete`/`Backspace` 依旧失效，看起来像"改了没用"。

用 `tools/reload-ime.ps1` 查谁还在用旧 DLL：

```powershell
powershell -File tools\reload-ime.ps1                     # 只列出（OLD / NEW）
powershell -File tools\reload-ime.ps1 -Restart explorer   # 顺手重启指定进程
```

判定依据是「进程启动时间 vs DLL 的 `LastWriteTime`」：启动早于 DLL 的就是旧代码。
`explorer.exe` 杀掉后一般会自愈（桌面外壳会自动重启），必要时手动跑一次 `explorer.exe`。

### 数据文件（`data/`，由 CMake 随 exe 分发）

| 文件 | 作用 | 来源 |
|---|---|---|
| `dict.bin` | 拼音词库 + 索引 | luna_pinyin.dict.yaml + CC-CEDICT |
| `charfreq.txt` | 单字语料字频（生僻词惩罚） | essay.txt |
| `userdict.txt` | 用户词自学习 | 运行时生成 |
| `enwords.txt` | 英文联想词表（**15 万词**，词频降序） | **wordfreq**（Apache-2.0，多语料聚合） |
| `t2s.txt` | 繁→简 **逐字**表 | OpenCC `TSCharacters.txt`（**Apache-2.0**） |
| `t2s_phrases.txt` | 繁→简 **词组**表（优先，消歧） | OpenCC `TSPhrases.txt`（**Apache-2.0**） |
| `extra.txt` | **补充词表**（手工维护，补词库缺口 / 自己加词） | 手工维护 |
| `userwords.txt` | **自动学到的词**（按使用记录自动增长） | 引擎运行时写入 |

**补充词表 `extra.txt`**：格式 `词<TAB>拼音(空格分隔)<TAB>词频`，词频可省略（缺省 10000），
音节必须是标准全拼音节（否则该行跳过），词与拼音都写简体。改完重启引擎生效。

**自动学词 `userwords.txt`**（同格式，引擎自己写）：当用户**采纳一个"词典里没有、由
词组拼接拼出来"的词**时（例如全拼 `zhegehaode` 拼出 `这个好的`），引擎把它连同音节序列
记进这个文件并立即加进词库 —— 所以补词表会**随着使用自己长大**，不用手工维护。
`extra.txt` 保持"手工维护"的定位，两者分开、互不覆盖。

- 只认 `JoinPhrase` 的产物：联想出来的长词音节数和当前输入不一致，
  按当前输入的音节序列记会写出**错误的拼音**。
- 上限 5000 条，超出不再记。
- 词频按使用次数递增（`10000 + 次数 * 1000`），越常用越靠前。

为什么需要它：词库源 `luna_pinyin + CC-CEDICT` 偏"词典条目"，**缺日常高频的组合式词** ——
实测 `做过 / 说了 / 看着 / 好的 / 我的 / 来了 / 是啊` 这类"动词+了着过""代词+的"全拼都查不到，
候选位就被生僻字占了。补进来之后它们都能排到第一个。

**生僻字过滤**：`luna_pinyin` 带了一批 CJK 扩展 A 区（`㮶㔹` U+3BB6/U+3528…）和注音符号
（`ㄕㄚ` U+3105…）条目，好词缺失时它们会顶到候选最前面，看着就是乱码。
`IsCommonText()` 只放行 CJK 基本区 / CJK 标点 / 全角 / 拉丁字母数字与少数符号，
其余整条候选丢弃。

**为什么需要繁→简**：词库源 `luna_pinyin.dict.yaml` 是朙月拼音、**以繁体字为主**，配套语料
（`essay.txt` / `charfreq.txt`）也偏繁。于是同音的简体字会被繁体字压下去 —— 实测
`charfreq.txt` 里 `與`=808、`与`=1，排序分差 807，`与` 被挤出 90 个候选之外，
表现出来就是**"敲 yu 看不到 与"**。

处理方式是**运行时转换**（不改词库）：

- 候选列表在**去重之前**统一 `ToSimp()`：`與`/`与` 转完都是 `与`，自然合并成一条并保留排名更高的。
- `Learn()` 也转，所以 `userdict.txt` 存的是简体，与候选一致。
- 转换顺序：**先按词组表做最长匹配（最多 10 字）消歧，再逐字查表**。
  词组表里 `乾隆 -> 乾隆` 这类**恒等映射是"不要转"的规则**，必须保留 ——
  否则会被逐字表的 `乾 -> 干` 变成"干隆"。（构建脚本一开始就踩了这个坑。）
- 表缺失时 `ToSimp()` 直接返回原文，退化成不转换，其它功能不受影响。

> 因为转换是独立的一层，将来要加**简/繁输出开关**只需在 `ToSimp()` 外面包一个判断。

## 安装 / 卸载

右键"以管理员身份运行"：

```bat
tools\register.bat     :: regsvr32 注册 + 启动 server
tools\unregister.bat   :: 停止 server + regsvr32 /u 注销
```

注册后按 `Win+空格`（或任务栏输入法指示器）选择 **nysrf 拼音**。

32 位那半要用 32 位的注册器单独注册（不注册也能用，只是 32 位程序的列表里会留个死档）：

```bat
C:\Windows\SysWOW64\regsvr32.exe build32\Release\nysrf.dll
```

> 注意选 **「nysrf 拼音」**（TSF 档案）。历史上曾注册过一个同名的 IMM32 假布局
> 「nysrf pinyin」（指向空实现，永远打不出字），已废弃并清理。

### 引擎自愈（不需要手动启动 server）

`nysrf.dll` 会在**输入法被激活时**自动拉起同目录的 `nysrf_server.exe`；若引擎中途被杀，
下一次按键还会再拉起。所以正常使用**不用手动开 server**，`register.bat` 里那句启动只是图个即时。

- 自愈带 4 秒节流，且只在命名管道**确实不存在**时才动手，不会重复启动、也不会踢掉别人已建立的连接。
- 建议同时配好开机自启（托盘菜单「开机自启」，或 `HKCU\...\CurrentVersion\Run` 下的 `nysrf`），
  免得每次登录后第一次打字才现启动。
- 诊断：`%TEMP%\nysrf-ime.log` 里搜 `[heal]` 可看到自愈记录。

### 管道必须保持多客户端（别改回单实例）

`nysrf_server` 的命名管道用 `PIPE_UNLIMITED_INSTANCES`，**每条连接一个工作线程**，引擎是全局
单例、用临界区串行化。这一点很关键：

> 早期是 `nMaxInstances = 1`。而 DLL 侧连上之后会把句柄一直留着，于是**第一个用到引擎的程序
> 就把那条唯一的连接独占掉**，其它程序（记事本 / 浏览器 / 编辑器…）拿到的全是
> `ERROR_PIPE_BUSY`，`Request` 失败 → `OnKeyDown` 只能 `eat=FALSE` → 按键原样穿透＝打出裸字母。
> 症状极具迷惑性：*谁先连上谁能打字*，看起来像"某个程序不支持"，其实是连接被饿死。

- 多实例下 BUSY 只是瞬态（服务端要循环回去才建出下一个实例），所以 DLL 侧
  `OpenPipeWait()` 会等一会儿重试，不因此丢键。
- 客户端侧的自检：`python tests/e2e_pipe.py`（管道全链路，9 个用例）。

### 引擎状态的分层：共享数据 vs 每连接会话

- **共享（整个进程一份）**：`EngineShared` —— `dict`（词库 + 索引，dict.bin 2.6MB）、
  `charFreq`（语料字频）、`boost`（用户词，自学习写入）。词库加载后只读，可被多个会话并发读；
  写入由 server 侧临界区串行化。**绝不能按连接复制**（会把词库复制 N 份）。
- **每连接一份**：`Engine` 会话 —— `raw` / `composing` / `cur` / `english` / `shiftPending`。
  这样 A 打了一半的拼音不会串进 B 的上屏。
  > 曾经是全局单例：测试里表现为 `edit2="吶喊你好"`——上一次会话残留的 `nahan` 被带进了
  > 这一次的上屏。改成按连接隔离后，同一测试连跑 3 次都是干净的 `你好`。
- **中英态**：多客户端下不存在"全局唯一"的中英态。状态窗的「中/A」作用于**最近按键的那个会话**
  （`NysrfToggleActiveEnglish()`），窗口上显示的只是最近一次响应/点击的结果。

自检方式（两客户端）：

```
A 打 nahan 但**不按空格**（留一个未上屏的组合串）
B 完整打 nihao + 空格   → 必须干净上屏 "你好"（不带 A 的残留）
A 再按空格              → 仍应上屏 "呐喊"（A 自己的组合态完好）
```


## 使用（M1）

| 按键 | 行为 |
|---|---|
| 字母 | 进入组合，候选窗跟随光标 |
| `'` | 音节分隔（xi'an） |
| 空格 / 数字 1-9 | 上屏**选中**的候选（默认是第一个）/ 直接上屏第 N 个 |
| **`←` / `→`** | **在拼音串里左右移动光标（高亮段跟着走）** |
| **`Home` / `End`** | **跳到拼音串首 / 串尾** |
| **`Delete`** | **删除光标后的一个字符** |
| **`↑` / `↓`** | **上下移动候选选择**（走到本页尽头自动翻页） |
| **`-` / PageUp** | **候选上一页** |
| **`=` / PageDown** | **候选下一页** |
| **回车** | **确认选中项（同空格）** |
| **Shift + 回车** | **原样上屏拼音字母**（保留原来的退路） |
| 退格 / Esc | 删除光标前一字 / 取消组合 |
| **标点键**（见下） | **中文模式输出全角标点**；组合中则是"选中项 + 标点" |
| Shift 独击 | 中/英切换 |
| 状态窗点击「中/A」 | 切换中英；「≡」打开托盘菜单 |

> **中文标点**：`ChinesePunct()` 在**中文模式下始终生效**，不要求处于组合中 ——
> 没打字时按 `,` 也该直接出 `，`（原来这套映射被写在"组合中"分支里，所以中文模式下
> 打不出中文标点，是 bug）。组合中按标点则上屏"选中项 + 标点"。
>
> | 键 | 全角 | 键 | 全角 |
> |---|---|---|---|
> | `,` / `Shift+,` | `，` / `《` | `.` / `Shift+.` | `。` / `》` |
> | `;` / `Shift+;` | `；` / `：` | `/` / `Shift+/` | `、` / `？` |
> | `[` / `Shift+[` | `【` / `｛` | `]` / `Shift+]` | `】` / `｝` |
> | `\` / `Shift+\` | `、` / `｜` | `` ` `` / `Shift+`` ` `` | `·` / `～` |
> | `-` / `Shift+-` | `－` / `——` | `=` / `Shift+=` | `＝` / `＋` |
> | `Shift+1` | `！` | `Shift+4` | `￥` |
> | `Shift+9` / `Shift+0` | `（` / `）` | | |
>
> **成对引号**：`'` 与 `Shift+'` 交替出 `‘`/`’` 与 `“`/`”`（按一下左、再按一下右）。
> 开合状态存在 `Engine::quoteOpen` 里，**故意不随 `Reset()` 清空** —— `Reset()` 每次上屏
> 都会调用，清了就永远只有左引号。
>
> 英文模式（Shift 独击切换）下这些键一律原样直通。
> 组合中的 `'` **仍是音节分隔符**（`xi'an`）、`-` `=` 仍是翻页，不会被标点抢走。

### 英文模式也会出候选（英文联想）

Shift 独击切到英文模式后，敲字母不再是"直通"，而是进一个**英文联想组合**：候选窗按前缀
从词频表里给出最常用的英文词，象搜狗那样。

| 键 | 行为 |
|---|---|
| 字母 | 进组合 / 继续输入；`Shift` 打的大写会被记住 |
| 空格 | 采纳**选中的候选**（默认第一个） |
| 数字 1-9 | 直接采纳第 N 个 |
| 回车 / Esc | **原样上屏已敲的字母**（不丢输入） |
| 退格 | 删一个字母；删空即结束组合 |
| 其它键（标点 / 方向键 / Tab…） | **结束联想并把已敲的字母提交掉，同时把这个键原样放给应用** |

- 大小写：`Hel` → 候选 `help`，采纳后是 `Help`；整串大写 `HEL` → `HELP`。
- 没匹配到候选时（例如敲一个没有英文词对应的串）不显示候选，回车/Esc 原样上屏。

**词表 `data/enwords.txt`**（`word<TAB>value`，**按词频降序** —— 前缀查询顺序扫到前 N 个
命中就是"最常用优先"，所以顺序即优先级）。来源 **wordfreq**
（`https://github.com/rspeer/wordfreq`，维基百科 / 字幕 / 新闻 / 推特 / Reddit 等聚合，
**包元数据标注 Apache-2.0**；其数据由多来源聚合，各来源授权不一）。

生成方式：**`tools/build-enwords.py`**（可复现，需 `pip install wordfreq`）：

```bat
pip install wordfreq
python tools\build-enwords.py
```

1. wordfreq 词频前 40 万里取**纯小写字母、长度 2~24**，保留前 15 万；
2. 丢掉 URL / 文件名噪声（`www` `http` `jpg` `exe` …，语料清洗不干净混进来的）；
3. 并入 **108 个人工整理的技术词**（开发 / 数据库 / 运维 / 网络 / 安全 / 算法 / 数据 / ML），
   排序时给它们 **`zipf + 0.9` 的加成** —— 不是堆到表尾。
   堆表尾会让 `kubernetes` 掉到 `kubota` 之后几十位；加成后它按"比同等罕见的词更该出现"
   的位置落座，**常见词仍然压得住它**（`kub` → `kubernetes` 第 1；`obs` → `observed`
   `observation` … `observability` 在后）。

> 为什么换掉最初的 `hermitdave/FrequencyWords`：那份来自 OpenSubtitles 字幕，日常口语
> 很全但几乎没有技术词 —— 实测 82 个开发/数据库词**缺 40 个**。换 wordfreq 后
> 扩到 **107 个技术词全部覆盖**（`kubernetes` `dockerfile` `stacktrace` `middleware`
> `refactor` `sql` `async` `webhook` `prometheus` `pytorch` …）。

文件缺失时英文模式自动退化为"纯直通"，其它功能不受影响。

**开关（觉得候选窗吵就关）**：注册表值

```
HKCU\Software\nysrf\EnSuggest   DWORD   缺省 1（开）
```

托盘菜单里也有勾选项 **「英文联想」**，与注册表值联动、**改完下一个按键就生效**
（引擎每个键都读 `EngineShared::enSuggest`，不用重启）。关掉后英文模式恢复成
"一律直通"的旧行为（字母直接进文档，不出候选）。用 `reg` 改也行：

```bat
reg add "HKCU\Software\nysrf" /v EnSuggest /t REG_DWORD /d 0 /f   :: 关
reg delete "HKCU\Software\nysrf" /v EnSuggest /f                  :: 恢复缺省（开）
```

> 实现要点：DLL 侧只有"吞键"时才会 `ApplyReply`，所以"结束联想 + 该键仍要正常输入"
> 靠协议新增的 `NysrfResp::passThrough`（先提交文本，再返回 `eat=FALSE`）。
> 没有这个标志就只能二选一：要么吞掉标点，要么丢掉已敲的字母。

> **拼音串编辑（搜狗习惯）**：`←` `→` 移动串内光标，之后的字母 / `'` **插在光标处**
> （不是追加到末尾），退格删光标前、`Delete` 删光标后。高亮段始终是**光标所在的那个音节**。
> 这几个键只在组合中生效并会被吞掉；不组合时照常交给应用。
> 光标位置与显示串的换算由 `Engine::GroupDisplay(&dispCursor)` 统一给出 —— 因为显示串会在
> 音节间补 `'`，直接拿 `raw` 的下标去切显示串必然错位。
>
> **候选选择与翻页**：引擎保留本次组合的**全部**候选（最多 90 个 = 10 页，每页 9 个）。
> `↑` `↓` 移动**选中项**（`selCand`），候选窗在选中项后面画一层高亮底色；
> 走到本页第一个/最后一个会**自动跨页**。
> **空格 / 回车 / `,` `.` `;` `/` 上屏的都是"选中项"**（默认就是第一个，所以不动选择时
> 行为与以前完全一致）。三条确认路径共用 `Engine::OnKey` 里的同一个 `CommitSelected()`，
> 不会再出现"某一条还用 cur[0]"的不一致。
> `Shift` + 回车走另一条路：**原样上屏拼音字母**（原来是回车的语义，保留这条退路）。
> `-` `=` / PageUp / PageDown 是**显式翻页**，翻过去后选中项回到页首。
> `,` `.` `;` `/` 已被"上屏 + 中文标点"占用，不能拿来翻页。
>
> 选中的底色默认由 `firstColor` 推出（约 18% 透明度），可以在主题里用
> `[candidate] selectBg=#AARRGGBB` 覆盖。

## 主题定制

编辑 `themes\*.theme`（INI 格式，UTF-8）：

- `bg=gradient(#a,#b,角度)` / `solid(#x)` / `#RRGGBB` / `#AARRGGBB`（透明底）
- `radius` 圆角、`shadow` 阴影、`firstGradient` 首选词渐变文字
- **选中候选的高亮**（`[candidate]` 段）：
  - **托盘菜单「选中高亮」可直接选**（4 项：淡色底 / 实色底+反白字 / 描边 / 下划线），
    选完立即生效并**弹出换肤预览**让你直接看到效果，同时持久化到
    `HKCU\Software\nysrf` 的 `SelectStyle`（`tint` / `solid` / `outline` / `underline`）。
    **手动选过的优先于主题文件**，切皮肤也不会被覆盖；删掉该值就回到主题文件的设置。
  - 主题文件里的写法 `selectStyle=tint|solid|outline|underline`，默认 `tint`
    （`tint` 淡色底 / `solid` 实色底+反白字 / `outline` 描边 / `underline` 仅下划线）
  - `selectBg=#AARRGGBB` 直接指定高亮色，写了就完全照它（不再按样式推透明度）
  - `selectText=#RRGGBB` 仅 `solid` 用：选中项的文字/序号色，默认白
  - 不写 `selectBg` 时按样式由 `firstColor` 推导：tint 18% / solid 100% / outline 与
    underline 85%（描边太淡会看不见）

托盘菜单切换皮肤后立即生效并持久化（`HKCU\Software\nysrf`）。

托盘菜单里的「换肤即预览」会弹出示例候选窗：组合串是 `ni'hao`，**候选取真实词库里
频次最高的词 / 字 / 英文**（排序口径与引擎一致：词频 + 用户使用次数加权），
而不是写死的示例词 —— 这样预览看到的颜色、字号、横竖排排版就是实际观感。

## 路线图

- [x] **M0** TSF 骨架：注册进系统、按键管道、组合上屏、候选窗跟随光标、10 套皮肤、托盘
- [x] **M1** 输入引擎 v1：luna_pinyin 单字 + CC-CEDICT 简体词（16.2 万词条）、八股文字频排序、
      全拼/简拼/撇号切分/词组拼接、用户词自学习（userdict.txt）、管道 E2E 测试 8/9
- [x] **M2-A 输入核心增强**：模糊音（11 对等价声母韵母）、QWERTY 智能纠错（邻键/换位/漏键）、
      长词联想强化（长度加成排序）、音节内光标编辑、成对引号、繁→简、候选翻页——E2E 15/15
- [ ] **M2-F** 现代词频语料替换古典字频（修 nihaoshijie→时节 时代偏差）
- [ ] **M1.1** 排序质量：接现代词频（wordfreq）修简拼候选时代偏差（如 bj 出不来北京）
- [ ] **M2** 交互 MVP：候选点击上屏（反向通道）、以词定字、二三候选、联想
- [ ] **M3** 词库与设置：设置界面、自定义短语、细胞词库导入导出
- [ ] **M4** 扩展：V 模式、符号/Emoji 面板、智能纠错、毛玻璃（DirectComposition）
- [ ] **M5** 发布工程：安装包、守护重启、兼容性矩阵

## 词库

- `data/dict.bin`：由 `assets/dict/luna_pinyin.dict.yaml`（Rime 明月拼音，单字/基础词）
  与 `assets/dict/cedict.raw`（CC-CEDICT，CC BY-SA 4.0，简体词）合并生成，
  16.2 万词条、420 音节。重新生成：`python scripts/convert_dict.py`（见脚本内说明，
  亦可用 tests/e2e_pipe.py 同款内联方式）。
- `data/charfreq.txt`：字频表，来自 Rime 八股文语料（rime-essay，LGPL），
  用于候选排序（词分值 = 各字最小频次）。
- `data/selftest_cases.txt`：E2E 用例；`data/test_userdict.txt`：自学习用例预置
  （复制为 exe 旁 userdict.txt 后重启 server 生效）。
- 已知偏差：八股文为古典语料，简拼候选存在时代偏差（M1.1 接 wordfreq 现代词频）。

## E2E 测试

```bash
# server 运行中，仓库根目录：
python tests/e2e_pipe.py
```

通过命名管道按 DLL 同款协议发键收候选，验证 切分/候选/排序/自学习 全链路。

## 已知限制（M1）

- 候选词暂不支持鼠标点击上屏（防焦点转移；M2 加反向通道）
- 毛玻璃皮肤（03）目前为半透明纯色，真 blur 需 DirectComposition（M4）
- 简拼候选存在古典语料时代偏差（M1.1）
- 仅 x64
  - 已补 x86：`build32\Release\nysrf.dll`（32 位 TSF TIP），用
    `C:\Windows\SysWOW64\regsvr32.exe` 注册；共用同一 CLSID/档案 GUID，注入 `WOW6432Node` 那半。
  - 仍未做：IMM32 输入通道（`nysrf.ime` 目前是透传空壳）。Chromium 类应用（ZCode / DSH / Chrome）
    实测能加载本 TIP，但即使在该窗口选中「nysrf 拼音」按键仍原样穿透；记事本等传统应用与
    TSF 应用正常。若要覆盖这类应用，需把 `nysrf.ime` 升级为真 IMM32 实现。

