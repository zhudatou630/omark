# Omark

为 [Omarchy](https://omarchy.org/) 构建的原生轻量文本阅读器与编辑器，专注于 Markdown。双击正文即可编辑对应源码，按 `Ctrl+E` 返回原处预览，无需先保存。

![Omark 阅读模式：中文排版、表格和 Python 代码高亮](docs/reading.png)

- **阅读**：大纲、全文搜索、沉浸模式、图片放大，以及按需渲染的公式、Mermaid 和 SVG。
- **编辑**：Markdown 高亮、列表续写、自动缩进和跨模式撤销。原子保存，保留 BOM 和换行格式。
- **标签页**：在同一窗口查看多个文档，各自保留草稿、撤销历史、搜索和阅读位置。只有一个标签时隐藏标签栏。
- **文件**：收藏文件和目录，快速打开最近 20 个文件，恢复阅读位置。外部修改自动刷新；存在未保存编辑时保留草稿并提示冲突。

<details>
<summary>查看源码编辑模式</summary>

![Omark 编辑模式：同一篇文档的 Markdown 源码](docs/editing.png)

</details>

## 从源码安装

在 Omarchy 上准备构建依赖。下列命令只将 Omark 安装到当前用户目录，不修改默认文件关联。

```bash
sudo pacman -S --needed git base-devel cmake qt6-base qt6-declarative qt6-svg md4c bubblewrap librsvg
git clone https://github.com/zhudatou630/omark.git
cd omark
bin/build
cmake --install build --prefix "$HOME/.local"
omark showcase.md
```

**公式与 Mermaid（可选，x86_64）**：在仓库中运行以下命令。脚本从 Arch 软件仓库和 GitHub 下载并校验 JKQTMathText 与 [mmdr](https://github.com/1jehuang/mermaid-rs-renderer)，不安装系统软件包。之后可离线渲染。

```bash
bin/renderers
cmake --install build --prefix "$HOME/.local"
```

界面跟随 Omarchy 语言设置，支持中文和英文，其他语言回退到英文。点击工具栏铅笔切换编辑模式，编辑时悬停可查看光标行列。快速打开、收藏、沉浸阅读和快捷键在「更多」菜单中，窄窗口下还可在这里切换标签。

工具栏的「外观」（窄窗口在「更多」中）可选择跟随系统、浅色或深色。默认跟随 Omarchy；指定明暗与系统一致时沿用系统配色，否则使用内置配色。选择会自动记住，不改变桌面主题。

不带参数运行 `omark` 打开首页。`omark README.md notes.txt` 或一次拖入多个文件可在同一窗口分别打开。重复打开同一文件会切换到已有标签。支持不超过 10 MiB 的 UTF-8 文件。图片从文档所在目录及其子目录加载，不请求网络图片。

超过 2 MiB 的文件以纯文本打开，仍可搜索、编辑和保存；Markdown 只显示源码，不做排版预览。此时最多 150,000 行、每行最多 65,536 个 UTF-16 码元。打开与保存使用相同限制，按实际文件字节数计算（含 BOM 和换行）。超限时提示原因，不截断文件或覆盖原件。

新建文件默认为 Markdown（`.md`、`.markdown`、`.mdown`、`.mkd`、`.mdx`）。其他文件按原文显示，不解析 Markdown，也不自动续写列表。可直接打开 `omark notes.txt`、`omark settings.json`，或通过「另存为」更改扩展名。

JSON、JSONC、YAML、TOML、INI、CONF 和常见源码在阅读、编辑时提供基础语法高亮，不会自动格式化。大文件和超长行会跳过高亮。

## 常用快捷键

| 快捷键 | 操作 |
| --- | --- |
| `Ctrl+T` / `Ctrl+N` | 新建首页标签 / 新建 Markdown 文档 |
| `Ctrl+O` / `Ctrl+P` | 打开文件 / 搜索收藏和最近文件 |
| `Ctrl+Tab` / `Ctrl+Shift+Tab` | 下一个 / 上一个标签 |
| `Ctrl+1` … `Ctrl+8` / `Ctrl+9` | 指定标签 / 最后一个标签 |
| `Ctrl+W` / 鼠标中键 | 关闭标签，关闭最后一篇文档后返回首页 |
| `Ctrl+Q` | 退出窗口，逐一确认未保存的文档 |
| `Ctrl+D` / `Ctrl+Shift+D` | 收藏当前文件 / 添加收藏目录 |
| `Ctrl+F` | 文内搜索 |
| `Ctrl+B` | Markdown：阅读时打开大纲，编辑时切换粗体 |
| `Ctrl+E` | 切换阅读与编辑 |
| `Ctrl+U` | Markdown：阅读时切换只读源码与排版预览，编辑时切换实时预览与纯源码 |
| `Alt+Z` | 切换自动换行（纯文本、Markdown 源码和编辑模式）。打开新文件时默认开启，不改变文件内容 |
| `Ctrl+S` / `Ctrl+Shift+S` | 保存 / 另存为 |
| `Ctrl+Shift+L` | 循环切换跟随系统、浅色、深色 |
| `F11` | 切换沉浸阅读 |
| `F1` / `Ctrl+?` | 查看当前模式的快捷键（阅读时也可按 `?`） |

## 开发

使用 C++17、Qt Quick 和 MD4C。运行 `bin/test` 构建并执行离屏测试，使用 `build/omark showcase.md` 检查示例文档。

[MIT License](LICENSE)
