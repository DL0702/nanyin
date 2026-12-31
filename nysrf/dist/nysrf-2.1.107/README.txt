# nysrf 拼音输入法

Windows 10 / 11 (x64) 的中文拼音输入法。自带词库与候选窗，支持整句、简拼、英文联想、
自学习（用过的词自动提前）与换肤。

## 安装

1. 解压整个文件夹到任意位置（**不要只解压单个文件**）。
2. 在文件夹里右键 `install.ps1` → **使用 PowerShell 运行**。
   （或在该目录打开 PowerShell，执行 `powershell -ExecutionPolicy Bypass -File install.ps1`）
3. 弹出的 UAC 点"是"。
4. 按 **Win+Space** 切换输入法，选 **nysrf 拼音**。
   如果列表里暂时没有它，**注销一次再登录**（让 CTF 重新枚举输入法）。

安装做了什么：

| 位置 | 内容 |
|---|---|
| `C:\Windows\System32\nysrf.dll` | 64 位输入法 DLL |
| `C:\Windows\SysWOW64\nysrf.dll` | 32 位输入法 DLL（32 位程序用，缺了它们打不了中文） |
| `%ProgramFiles%\nysrf\` | 引擎 `nysrf_server.exe` + 词库/字频/简繁/英文词表 + `themes\` |
| `HKLM\...\CurrentVersion\Run` | 登录自启动引擎 |
| `控制面板 → 程序和功能` | 卸载条目 |

## 卸载

右键 `uninstall.ps1` → 使用 PowerShell 运行（一次 UAC）。
自学习积累的词表会先备份到 `%LOCALAPPDATA%\nysrf-backup\`。

## 使用

| 操作 | 说明 |
|---|---|
| 打拼音 | 出候选窗，空格或数字键上屏 |
| `↑` `↓` | 上下选候选 |
| `,` `.` 或 `←` `→` | 翻页 |
| 简拼 | `bj`→北京、`wm`→我们、`zhongguo`→中国 |
| 容错 | 多打一个字母（`nihhao`→你好）、相邻键打错都能纠 |
| 自学习 | 用过的词自动排到最前，次数越多越靠前 |
| 中英切换 | 托盘菜单 / 状态窗 |
| 换肤 / 高亮样式 | 托盘菜单，或改 `HKCU\Software\nysrf` 下的值 |
| 控制台中文 | cmd / PowerShell 里直接打，走"提交式"通道（拼音显示在候选窗里） |

## 常见问题

**装完按 Win+Space 找不到 nysrf？**
注销或重启一次。CTF 的输入法列表在登录时枚举。

**候选窗不出现？**
引擎没在跑。检查任务管理器里有没有 `nysrf_server.exe`，没有就手动运行
`%ProgramFiles%\nysrf\nysrf_server.exe`。

**某个软件里打不了中文？**
32 位软件需要 `SysWOW64\nysrf.dll`（安装脚本会一起装）。UWP/商店应用走系统输入法框架，
正常情况下也能用。

**杀软/SmartScreen 报警？**
当前版本没有代码签名，属于预期现象，选择"仍要运行"即可。

## 技术说明（给维护者）

* 输入法本体是 TSF TIP（`ITfTextInputProcessor` + 键盘 sink），注册走 DLL 自带的
  `DllRegisterServer`（内部用 `ITfInputProcessorProfiles` / `ITfCategoryMgr`）。
  **手写注册表键系统不认**，别试图绕过 COM API。
* 引擎（`nysrf_server.exe`）负责全部输入逻辑，通过命名管道 `\\.\pipe\nysrf-ipc` 与 DLL 通信。
  数据文件必须和引擎**同目录**（引擎按自身目录找 `dict.bin` 等）。
* 控制台（conhost）不发 TSF 组合，走"提交式"通道：完全不开组合，拼音显示在候选窗，
  选中后用纯文本插入上屏。这样绕开了 conhost 把组合文字当普通输入吃掉的问题。
* 二进制静态链接 CRT（`/MT`），不依赖 VC++ 运行库。
* 词库 `dict.bin` 的真实词频由 `tools/build-dict-freq.py` 用 jieba 词表生成；
  改完要重新构建（CMake 会把 `data\dict.bin` 拷到引擎目录）。
