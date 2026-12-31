# nysrf

Windows 拼音输入法。软件目录：[`nysrf/`](nysrf/)。

| 项 | 内容 |
|---|---|
| 软件名称 | nysrf |
| 当前版本 | 2.1.107 |
| 平台 | Windows（TSF）；Linux 移植见 `nysrf/linux/` |
| 安装包 | `nysrf/dist/nysrf-2.1.107-setup.exe` |
| 绿色包 | `nysrf/dist/nysrf-2.1.107.zip` |

## 组成

- `nysrf/ime/`：TSF 文本服务 `nysrf.dll`
- `nysrf/server/`：引擎与候选窗 `nysrf_server.exe`
- `nysrf/data/`：词库与字频
- `nysrf/themes/`：皮肤

## 构建

在 `nysrf/` 目录执行：

```bat
build.bat
```

详细说明见 [`nysrf/README.md`](nysrf/README.md)。
