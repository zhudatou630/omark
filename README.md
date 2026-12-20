# Omark

为 [Omarchy](https://omarchy.org/) 构建的原生 Markdown 阅读器和源码编辑器。双击正文即可编辑对应源码，按 `Ctrl+E` 返回原处预览，无需先保存。

![Omark 阅读模式：中文排版、表格和 Python 代码高亮](docs/reading.png)

- **阅读**：大纲、全文搜索、沉浸模式、图片放大，以及按需渲染的公式、Mermaid 和 SVG。
- **编辑**：Markdown 高亮、列表续写、自动缩进和跨模式撤销。原子保存，保留 BOM 和换行格式。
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

不带参数运行 `omark` 打开首页，或用 `omark 文件名.md` 直接阅读。支持不超过 2 MiB 的 UTF-8 文件。图片从文档所在目录及其子目录加载，不请求网络图片。

## 常用快捷键

| 快捷键 | 操作 |
| --- | --- |
| `Ctrl+P` | 搜索收藏和最近文件 |
| `Ctrl+D` / `Ctrl+Shift+D` | 收藏当前文件 / 添加收藏目录 |
| `Ctrl+F` | 文内搜索 |
| `Ctrl+B` | 阅读时打开大纲，编辑时切换粗体 |
| `Ctrl+E` | 切换阅读与编辑 |
| `Ctrl+S` / `Ctrl+Shift+S` | 保存 / 另存为 |
| `F11` | 切换沉浸阅读 |
| `F1` | 查看快捷键 |

## 开发

使用 C++17、Qt Quick 和 MD4C。运行 `bin/test` 构建并执行离屏测试，使用 `build/omark showcase.md` 检查示例文档。

[MIT License](LICENSE)
