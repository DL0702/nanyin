# nysrf

Windows 拼音输入法。软件目录：[`nysrf/`](nysrf/)。

| 项 | 内容 |
|---|---|
| 软件名称 | nysrf |
| 当前版本 | 2.1.108 |
| 平台 | Windows 10 / 11；Linux 移植见 [`nysrf/linux/`](nysrf/linux/) |
| 安装包 | [`nysrf/dist/nysrf-2.1.108-setup.exe`](nysrf/dist/nysrf-2.1.108-setup.exe) |
| 绿色包 | [`nysrf/dist/nysrf-2.1.108.zip`](nysrf/dist/nysrf-2.1.108.zip) |
| Releases | [已发布版本](https://github.com/DL0702/nanyin/releases) |

## 安装

1. 下载并运行安装包。
2. 按 `Win+Space` 选择 **nysrf 拼音**。

启动后会向 GitHub 查询最新 Release。托盘菜单「检查更新」可立即再查一次；「自动检查更新」默认开启。发现新版本时弹出托盘通知，点击后打开下载页。

## 组成

- [`nysrf/ime/`](nysrf/ime/)：64 位 TSF 文本服务 `nysrf.dll`
- [`nysrf/ime32/`](nysrf/ime32/)：32 位 TSF
- [`nysrf/server/`](nysrf/server/)：引擎与候选窗 `nysrf_server.exe`
- [`nysrf/data/`](nysrf/data/)：词库与字频
- [`nysrf/themes/`](nysrf/themes/)：皮肤

## 构建

在 `nysrf/` 目录执行：

```bat
build.bat
```

详细说明见 [`nysrf/README.md`](nysrf/README.md)。
