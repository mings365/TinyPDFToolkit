# Tiny PDF Toolkit 1.3

[简体中文](#中文) · [English](#english) · [下载 / Download](https://github.com/mings365/TinyPDFToolkit/releases/tag/v1.3) · [SHA-256](https://github.com/mings365/TinyPDFToolkit/releases/download/v1.3/SHA256SUMS.txt)

**Windows 10 / 11 x64** · 离线单文件 PDF 工具箱 · Portable, offline PDF tools for Windows

## 中文

将跨页扫描件切成单页，把多份文档合并成带书签的 PDF，或将讲义排成可双面打印的小册子。13 项工具共用一个 EXE，支持中英文界面、批量处理和命令行。文件在本机处理，无需安装 Python 或 PDF 阅读器。

### 快速开始

1. [下载 1.3 版 EXE](https://github.com/mings365/TinyPDFToolkit/releases/download/v1.3/Tiny-PDF-Toolkit-1.3-x64.exe)，双击运行。右上角 **Languages** 可切换语言。
2. 拖入文件或文件夹，调整顺序，选择工具。页码从 1 开始，按文档实际页序计算。例如 `1-3,5` 选择前 3 页和第 5 页。
3. 确认输出路径后开始处理。单文件默认保存在原目录，多文件默认使用 `output` 子目录。程序禁止覆盖输入文件，默认也不覆盖已有结果。

| 用途 | 工具 |
| --- | --- |
| 整理文档 | 已知密码解密、合并与书签、页面提取、按页码拆分、删除、旋转、全文倒序 |
| 印刷排版 | 左右或上下切分、骑马订、2 / 4 合 1 |
| 标注与转换 | 页码、文字水印、JPEG / PNG 转 PDF |

### 如何选择裁剪模式

切分、骑马订和多页合一默认使用**快速模式**。它限制显示和打印范围，界外文字和图片仍可能被提取。**只交付半页时，请开启严格裁剪并明确选择要导出的一侧。** 保留两半会把两侧放在同一个 PDF 中。

严格模式重建支持的文字、矢量和图像，按原始像素裁图。拼版先取每个源页 CropBox 与 MediaBox 的交集。遇到可能切穿字形、复杂跨界路径、未支持的字体或批注，或写后核验失败时，程序拒绝该文件，不回退到快速模式。

严格输出默认不加密，舍弃原书签、附件和元数据。保留区内被遮盖的信息仍可能存在。处理签名文件会使原签名失效，程序默认拒绝修改。使用前请查阅[详细中文手册](docs/guide.zh-CN.md)和[严格裁剪支持范围](docs/1.3/REPORT.md)。

下方提供[命令行示例](#cli)和[编译与验证步骤](#build)。[67 项回归测试](docs/1.3/verification.json)与[隐藏内容残留验证](docs/1.3/residue.json)在 Windows 10 x64 上通过，尚未在 Windows 11 实机验证。

## English

Split scanned spreads into individual pages, merge documents with bookmarks, or arrange handouts for duplex booklet printing. All 13 tools run locally in one executable with a bilingual desktop interface and a command line. No Python installation or PDF reader is required to run the app.

### Quick start

1. [Download the 1.3 executable](https://github.com/mings365/TinyPDFToolkit/releases/download/v1.3/Tiny-PDF-Toolkit-1.3-x64.exe) and run it. Use **Languages** in the upper right to switch between English and Simplified Chinese.
2. Drop files or folders into the window, arrange them in order and select a tool. Page numbers count from 1 in physical document order. For example, `1-3,5` selects the first three pages and page five.
3. Check the destination and start processing. Single inputs default to the source folder. Batches use an `output` subfolder. The app protects input files and refuses to overwrite existing results by default.

| Task | Tools |
| --- | --- |
| Organize | Decrypt with a known password, merge with bookmarks, extract, split by page range, delete, rotate, reverse |
| Print | Cut spreads vertically or horizontally, impose booklets, arrange 2 or 4 pages per sheet |
| Mark and convert | Add page numbers, apply text watermarks, convert JPEG or PNG images to PDF |

### Choosing a crop mode

Cut, booklet and N-up default to **visual cropping**. Text and images outside the visible area may still be recoverable. **To share just one side of a spread, enable strict cropping and export only that side.** Keeping both halves delivers both in the same PDF.

Strict mode rebuilds supported text and vector paths and crops images at their original sample resolution. Imposition uses each source page’s CropBox intersected with its MediaBox. A cut through a glyph, a complex crossing path, unsupported fonts, annotations or failed output checks can cause the file to be rejected. There is no automatic fallback to visual cropping.

Strict output is unencrypted by default and omits original bookmarks, attachments and metadata. Content obscured inside the retained area may remain recoverable. Modifying signed files invalidates their signatures and is blocked by default.

## CLI

在下载目录运行 PowerShell。依次演示仅导出左半页、骑马订和四合一。

Run PowerShell in the download folder. These examples export the left half only, create a booklet and place four pages per sheet.

```powershell
$exe = ".\Tiny-PDF-Toolkit-1.3-x64.exe"
& $exe --cli --operation cut --crop-mode strict --cut-half first --input spread.pdf --output left.pdf
& $exe --cli --operation booklet --crop-mode strict --input cropped.pdf --output booklet.pdf
& $exe --cli --operation nup --nup 4 --crop-mode strict --input cropped.pdf --output four.pdf
```

`--cut-horizontal` 切为上下两半，`--cut-reverse` 交换先后顺序。`first` 和 `second` 按输出顺序计算。标准输出为 UTF-8 JSON。退出码 `0` 表示成功，`2` 表示全部或部分失败，`3` 表示取消。

Use `--cut-horizontal` for top and bottom halves. `--cut-reverse` swaps their order. `first` and `second` follow output order. Read UTF-8 JSON from stdout. Exit codes are `0` for success, `2` for failure or partial failure and `3` for cancellation.

## Build

开发环境需要 Windows x64、Python 3.12、7-Zip 和 Poppler 的 `pdftoppm`。在仓库根目录执行以下命令。首次构建需联网获取工具链和[固定版本依赖](tools/sources.lock.json)。

On Windows x64, install Python 3.12, 7-Zip and Poppler with `pdftoppm` on PATH. Run these commands from the repository root. The first build downloads the toolchain and [pinned dependencies](tools/sources.lock.json).

```powershell
python tools/setup_dev.py
python build.py --deps
python build.py --app --tests
python tests/regression.py --release
```

本地生成的应用位于 `bin/Tiny PDF Toolkit.exe`。独立残留检查另需 pikepdf 和 PyMuPDF。

The native C++20 / Win32 build produces `bin/Tiny PDF Toolkit.exe`. The independent residue check additionally requires pikepdf and PyMuPDF.

```powershell
python -m pip install pikepdf PyMuPDF
python docs/1.3/check_residue.py
```

All [67 regression tests](docs/1.3/verification.json) and the [residue checks](docs/1.3/residue.json) passed on Windows 10 x64. Windows 11 has not been tested on physical hardware.

[第三方许可 / Third-party notices](src/third_party_notices.txt) · [测试日志 / Test log](docs/1.3/regression.log)
