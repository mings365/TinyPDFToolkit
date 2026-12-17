# Tiny PDF Toolkit 1.3

面向 Windows 10 / 11 x64 的离线 PDF 小工具。交付文件为 `bin/Tiny PDF Toolkit.exe`：Win32 原生界面，QPDF、zlib、libjpeg 和 C++ 运行库静态链接。无需安装运行环境，不解压引擎，不运行外部 PDF 工具，不联网处理文件。第三方许可已嵌入 EXE。

[返回首页](../README.md) · [验收报告](1.3/REPORT.md)

## 功能

| 工具 | 操作 |
|---|---|
| 批量解密 | 空密码或已知密码解密，逐文件报告结果，不破解未知密码 |
| 合并与书签 | 按列表顺序合并，可生成文件名一级书签，保留内部书签层级并重映射目标页，复制表单和批注 |
| 页面提取 | 指定页码、范围、排列顺序及奇偶页筛选 |
| 切分页面 | 一页等分为上下或左右两页；可选上 / 下、左 / 右哪半在前；支持全部、指定页码及奇偶页，严格模式可单独导出一侧 |
| 页面拆分 | 空规则逐页输出；分号分组输出；支持多文件批量拆分 |
| 页面删除 | 删除指定页面，报告删除和保留数量；禁止删除全部页面 |
| 页面旋转 | 相对当前方向顺时针旋转 90° / 180° / 270°；支持全文、指定页码、奇数页、偶数页、范围内奇偶页 |
| 全文倒序 | 反转全文页面顺序 |
| 骑马订 | 自动补齐至 4 的倍数，按装订顺序双联拼版，可选中缝线 |
| 2 / 4 合 1 | A4 横向或纵向、毫米边距、等比居中、是否允许放大、可选分隔线 |
| 页码 | 底部居中 / 靠右，起始页、起始编号、自定义格式和字号 |
| 文字水印 | 中文、英文、括号等字符；字号、颜色、不透明度、角度、位置和应用范围；重复页面共用矢量资源 |
| 图片转 PDF | JPEG / PNG，顺序调整，A4 / 原图尺寸，EXIF 方向和透明背景；适合直接嵌入的 JPEG 不重编码 |

页面处理不通过整页截图重新生成 PDF。严格裁剪会重建有效内容，支持范围见下文。拼版与文字定位处理旋转、裁剪框、非零坐标原点及 UserUnit。

## 使用

默认位置按实际输入文件数量决定：一个文件保存在源文件同目录，多个文件才使用各源目录的 `output` 文件夹。单个文件的拆分和切分同样保存在源目录；均可手动修改输出位置。

界面支持简体中文和 English，默认跟随系统语言（中文系统显示中文，其他系统显示英文）。右上角“关于”左侧的 **Languages** 菜单可选择“跟随系统 / System”“简体中文”或“English”，立即生效并保存选择。切换保留文件列表、选择状态、已填参数和输出路径。偏好保存在当前用户的 Windows 设置中，不需要管理员权限。

双击 EXE，在上方添加或拖入文件 / 文件夹，在下方 Tab 切换工具和参数，然后开始处理。功能位置固定，不随选择换行。列表支持 Ctrl / Shift 多选、Ctrl+A 全选、Delete 移除列表项、批量上移 / 下移、清空和去重；文件夹按自然文件名顺序展开，可选包含子文件夹。

- 添加单个 PDF 后，输出栏直接填写完整路径，例如 `D:\032_output.pdf`；可直接手动编辑，或点击“另存为”选择其他路径和文件名。
- 批量命名用 `{name}` 代表原文件名；批量默认在各原文件目录新建 `output` 文件夹保存；不同原目录时，路径为 `{dir}\output\{name}_output.pdf`，其中 `{dir}` 表示每个源文件所在目录。可以改成统一目录，例如 `D:\Out\{name}_output.pdf`。
- 合并和图片转 PDF 按列表顺序生成一个文件，默认取首个输入文件名，批量时位于首个输入目录的 `output` 文件夹；其余工具逐文件处理，单个文件失败会报告并继续其他文件。拆分在输出文件名后添加 `_page_N` 或 `_part_N`。
- 开始写入前检查所有目标文件是否重名或与任意输入冲突；不同目录同名文件输出到统一目录时，需要先调整名称或分开处理。切换 Tab 保留已填写参数。
- 默认拒绝覆盖已有结果，输入文件始终禁止覆盖，包括硬链接别名。勾选覆盖输出时会再次确认。
- 任务和文件夹扫描均在后台线程运行，可取消；关闭窗口会先取消、清理并等待线程退出。批量任务取消时，已完成的输出会保留并列出。
- 结果先写入同目录随机临时文件，完成并落盘后原子提交。失败或取消清理未提交的临时结果，不破坏已有文件。
- 已签名文件默认拒绝修改；明确允许后才继续，并提示原签名会失效。
- 已知密码在界面使用密码框输入，不写日志或配置。命令行通过 UTF-8 密码文件读取，不接受密码值参数。
- 处理完成后可点击“打开输出位置”进入结果所在文件夹。
- 点击右上角“关于”或按 F1 查看软件简介、版本及[项目主页](https://github.com/mings365/TinyPDFToolkit)；完整第三方许可可通过 `Tiny PDF Toolkit.exe --licenses` 读取。

### 页码规则

使用从 1 开始的**实际页序**，与纸面文字或 PDF 页码标签无关。

```text
1-3, 5       第 1、2、3、5 页，逗号和连字符附近允许空格
5,3,1        按指定顺序提取
1-4; 5-8     拆分为两个文件
2-10 + 奇数页  旋转原文档第 3、5、7、9 页
```

旋转只修改选中的页面，未选页面不变。倒序工具只执行全文倒序。删除必须明确填写页码，避免空输入删除全文。

### 页码与水印

编号格式支持 `{n}` 和 `{total}`，例如 `第 {n} 页 / 共 {total} 页`、`Page {n}`、`- {n} -`。从所选起始页开始按原文档页序编号；奇偶筛选不会把中间未显示的页码重新压缩编号。不需要编号的前置页面由用户设置起始页，例如前 3 页不编号，设起始页为 4、起始编号为 1。若筛选后没有需要编号的页面，会提示错误且不生成输出。

页码及水印使用系统字体生成**矢量轮廓**，打印和缩放保持清晰，无需附带中文字体；新增文字不是可复制、可搜索的文字。字号是上限，若倾斜后的文字超出可见区域，会自动缩小并提示。水印不是防篡改或不可移除保护。

### 1.3 严格裁剪

切分页面、骑马订和 2 / 4 合 1 默认使用快速模式。若需移除原页可见区域外的内容，勾选**严格裁剪（移除界外内容）**。拼版按各源页的 CropBox 与 MediaBox 交集处理，完成裁剪后再放入格子。若原文件本身没有裁剪框限制，拼版会保留完整页面。

**只交付一侧时**，请在切分页面中勾选严格裁剪，再在“导出范围”中选择具体的左、右、上或下半页。确认方向、顺序及选页后再开始。选择两半均保留时，两侧内容仍在同一文件内。仅导出一侧时只输出选中页的对应半页，未选页不交付。两半均保留时，未选页按原可见范围重建为一页。

- 支持常用 PDF 标准西文字体的可打印 ASCII，以及符合 STSong-Light、UniGB-UCS2-H 预定义配置的汉字。支持简单矩形、水平和垂直平头直线、完全在内的常见路径、可解析的嵌套 Form，以及边界对齐像素的 8 位灰度或 RGB 图片。图片按原采样裁剪后重新压缩，文件大小可能增加。
- 裁剪线可能穿过字形、跨界复杂路径、未支持的字体或编码、含批注的页面、图层、透明蒙版、非像素对齐的图片边缘、无法解释的指令或输出核验失败时，拒绝该文件，不自动切回快速模式。批量处理的其他独立文件仍可完成。
- 严格模式重新生成 PDF，去除原书签、附件、文档元数据和原始资源表。输出默认不加密。它限定的是裁剪范围，不能检测保留区域内被其他图形遮挡的信息、隐写或原件副本。不能代替对文件全部敏感信息的检查。

命令行使用 `--crop-mode visual|strict`，默认为 `visual`。`--cut-half both|first|second` 适用于切分，单侧选项仅允许严格模式。第一半和第二半按实际输出顺序计算，`--cut-reverse` 会互换其物理位置。下例依次为仅左半、仅下半、骑马订和 4 合 1。

~~~powershell
$exe = ".\bin\Tiny PDF Toolkit.exe"
& $exe --cli --operation cut --crop-mode strict --cut-half first --input spread.pdf --output left.pdf
& $exe --cli --operation cut --crop-mode strict --cut-horizontal --cut-half second --input spread.pdf --output bottom.pdf
& $exe --cli --operation booklet --crop-mode strict --input cropped.pdf --output booklet.pdf
& $exe --cli --operation nup --nup 4 --crop-mode strict --input cropped.pdf --output four.pdf
~~~

成功的严格处理会返回 `STRICT_CROP` 提示，快速模式返回 `CLIPPED_CONTENT_RETAINED`。调用者仍需核对退出码、`outputs` 和 `errors`。方括号中的页码为源文件的物理页序。

### 切分页面

“切分页面”把每张选中页面等分成两张，按原文档页序输出到一个 PDF；与“拆分页面”按页码分成多个文件不同。

- 纵向切割：分成左右两页，选择左页在前或右页在前。
- 横向切割：分成上下两页，选择上页在前或下页在前。
- 页码留空处理全部页面，也可填写范围并筛选奇偶页。快速模式保留未选页面。
- 方向按阅读时看到的页面判断，适配旋转、裁剪框、非零原点和 UserUnit。书签定位到原页切分后的第一个输出页。
- 切分保留文字、矢量与图片；跨边界批注的可见外观可能转为静态内容，程序会提示。快速模式只修改显示范围。严格模式的导出范围和限制见上文。

命令行：`--operation cut`，默认左右切割、左页在前；`--cut-horizontal` 切成上下两页，`--cut-reverse` 让右半或下半在前。

### 骑马订打印

默认选 A4 横向、0 mm 额外边距，两张原始可见页面分别等比居中放入左右半页。按 CropBox 与 MediaBox 的交集裁剪，忽略可能残留的整跨页 TrimBox；只打印可见范围，不拉伸，保留原页自身留白。双面打印时选择**沿短边翻转**，再沿中缝对折。总页数不是 4 的倍数时自动补空白页。更改纸张方向后需确认打印机的翻转方式。

## 保真范围

**快速模式下，切分、骑马订、N 合一只裁剪显示和打印范围，文件内部仍可能含有画面外的文字或图片。即使再单独提取半页，也不能用于脱敏。** 界面会在处理前提醒，命令行在结果中返回提示。

提取、删除、倒序及拆分会按实际页序重建阅读器页标签，包括罗马数字、前缀和编号重置。选页始终按从 1 开始的物理页序。

以下为普通操作与快速模式的保真范围。普通页面操作保留原文档结构，删除 / 提取会移除不再指向保留页的内部书签及无关页面的表单字段。合并和拆分重建页面、表单及内部书签；拼版书签定位到对应输出纸张。复杂交互链接、文档级附件、命名目标和标签阅读顺序不能一概保证，相关操作会给出检查提示。拼版时，裁剪区域外的批注不复制；跨裁剪边界且有外观的控件保留可见部分并转为静态内容、提示交互变化；缺少可用外观时明确报错，避免错误显示。页面删除不作为敏感内容安全擦除工具。

解密输出取消加密；在原文档上旋转、加页码等操作保留其加密参数。合并、拆分、切分、拼版和图片转换生成新文档，默认不加密。对加密输入执行这些 PDF 重组操作时，界面会请求确认，命令行保持无交互并报告保护状态。

不包含 WinPE 兼容、PDF 预览、OCR、PDF 转 Word、正文编辑、扫描件图像压缩和未知密码破解。

## 工程结构

```text
src/main.cpp                 入口、CLI 参数和 JSON 输出
src/ui.cpp / ui.h            Win32 控件、后台任务、确认和提示
src/planning.cpp             命名、目标路径和颜色校验
src/strict_crop.cpp          严格裁剪的内容重建、资源检查和写后复核
src/document.cpp / .h        页标签、书签、页面变换、表单及文字叠加
src/toolkit.h                参数与结果接口
src/language.h               中英文文案、系统语言与偏好
src/engine.cpp               任务调度、页码选择、拆分预检和原子输出
src/graphics.cpp             WIC 图片、系统字体矢量轮廓
src/app.manifest / app.rc     DPI、长路径和嵌入许可
tools/bootstrap.py           获取校验后的固定版本依赖源码
tools/sources.lock.json       来源、版本和 SHA256
tools/audit_pe.py             x64 / 系统 DLL 依赖审计
tests/regression.py           本地生成样本的功能与渲染回归
tests/ui_selftest.cpp         原生界面布局、参数、线程和安全关闭集成测试
build/                       构建缓存、日志、临时测试数据
.deps/                       构建时生成的第三方源码缓存
bin/Tiny PDF Toolkit.exe           唯一运行文件
```

## 构建

使用 Python 3.12、w64devkit 2.10.1、7-Zip 和 Poppler。已有工具链可用 `W64DEVKIT` 指定，默认优先查找项目内 `.deps/w64devkit`，再查找 `%LOCALAPPDATA%\CodexTools\pdf-toolkit\w64devkit`。首次准备开发环境可运行 `python tools/setup_dev.py`，下载并校验工具链、独立 QPDF，安装项目内 Python 测试依赖。需自行提供 7-Zip 和 pdftoppm。应用运行无需这些工具。

固定依赖：QPDF 12.4.2、zlib 1.3.1、libjpeg-turbo 3.1.3。首次构建需联网下载源码，后续使用本地缓存；压缩包按锁文件校验。QPDF 使用原生加密实现，不引入 OpenSSL。JPEG 未启用外部汇编器，以简化工具链。

```powershell
python build.py --deps
python build.py --app --tests
```

修改应用后只需：

```powershell
python build.py --app
```

依赖版本变更后运行 `python build.py --deps`，更新许可时运行 `python tools/update_notices.py` 并重新编译。发布构建自动审计 EXE 导入表，拒绝非系统 DLL 和意外延迟加载依赖。详细编译日志在 `build/`。

## 测试

测试使用 pypdf、reportlab、Pillow；渲染差分使用 Poppler `pdftoppm.exe`，可通过 `PDFTOPPM` 指定。`QPDF_VALIDATOR` 可指定独立 qpdf 验证器。独立验证器为开发工具，发布 EXE 不使用这些文件。

```powershell
python build.py --app --tests
python tests/regression.py --release
```

严格模式要求原生自测程序、独立 QPDF、Poppler 和 PE 审计可用，任一跳过均不能通过。去掉 `--release` 可做日常回归。性能对照使用 `python tests/benchmark.py 旧版路径 新版路径`。所有 PDF、图片和结果均在 `build/regression-*` 下生成，不读取个人文档。结果及被测二进制 SHA256 记录在 `build/verification.json`；不能跳过渲染后声称完成渲染验收。

## 命令行

`--version` 显示版本，`--licenses` 查看第三方许可。

同一个 EXE 支持自动化调用。标准输出为 UTF-8 JSON；退出码：0 成功、2 失败或批量部分失败、3 取消。命令行不显示窗口或询问对话框。

1.2.1 保留原 JSON 字段，新增 `output_encrypted`，按 `outputs` 顺序报告每个已提交文件是否加密。新增 `diagnostics`，其中 `code`、`input` 和 `message` 分别表示诊断代码、来源和本地化提示。当前提供 `OUTPUT_UNENCRYPTED`、`CLIPPED_CONTENT_RETAINED`、`SIGNATURE_INVALIDATED`。其他提示仍通过 `warnings` 返回。

单个显式输出文件须以 .pdf 结尾。解密和拆分的旧式目录参数保留旧默认名称，指定 `--output-name` 时按批量规则展开模板。兼容入口会拒绝路径分隔符和非 PDF 扩展名。批量拆分发现源文件身份、大小、修改时间或页数变化时，停止该文件并报告，已提交的结果保留。

```powershell
& ".\bin\Tiny PDF Toolkit.exe" --cli --operation rotate --input "input.pdf" --output "output.pdf" --pages "2-10" --parity odd --angle 90
```

`--operation`：`decrypt merge extract split delete rotate reverse booklet nup numbers watermark images cut`。

公共参数：`--language zh|en|system`（仅本次调用，不修改保存的界面偏好）、`--input`（可重复）、`--output`、`--pages`、`--parity all|odd|even`、`--password-file`、`--overwrite`、`--allow-signed`。

旋转与拼版：`--angle 90|180|270`、`--nup 2|4`、`--portrait`、`--margin-mm`、`--lines`、`--no-enlarge`。

书签：`--no-filename-bookmarks`、`--no-preserve-bookmarks`。

页码：`--first-page`、`--first-number`、`--right`、`--number-format`、`--font-size`。

水印：`--text`、`--font-size`、`--opacity`（不透明度，0—1）、`--text-angle`、`--color`（RRGGBB）、`--position center|bottom-center|bottom-right|top-left|top-right`。

图片：`--image-original-size`。测试用确定性取消：`--cancel-after`。

### 批量命令行

不指定 `--output` 时，单文件默认使用原目录和 `_output.pdf`；实际处理多个输入文件时默认保存到各源目录新建的 `output` 文件夹。`--input` 可重复并接受文件夹；`--recursive` 包含子文件夹。指定 `--batch-output` 后，`--output` 为已有输出目录，`--output-name` 为文件名模板（默认 `{name}_output.pdf`）。合并和图片转换仍生成一个 PDF。原有显式输出路径命令仍可使用；解密 / 拆分的旧式输出目录及命名仅为兼容命令行保留。

```text
"Tiny PDF Toolkit.exe" --cli --operation rotate --input D:\Docs --batch-output --output D:\Out --output-name {name}_rotated.pdf --parity odd --angle 90
```

批量输出目录会按需创建；可通过输出栏 / `--output` 改为其他目录，命令行 `--batch-output --output "{dir}"` 表示直接保存到各原目录。递归扫描默认跳过名为 `output` 的子目录，避免再次处理已生成结果；显式添加该目录仍可处理。独立处理工具遇到单个失效文件会报告并继续，合并 / 图片集合则避免缺失输入造成静默不完整输出。

图片转换按行压缩非直接嵌入的数据，集合压缩流总量限制为 256 MiB，超过时提示分批处理；单图最多一亿像素。旋转 90° 类 EXIF 图片仍需要一张源图的解码缓冲。

