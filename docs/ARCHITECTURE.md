# LeafRead 架构说明

## 1. 总览

LeafRead 是一个原生 Win32 桌面程序，单线程、消息驱动：

```
WinMain / 主消息循环 (main.c)
  ├─ Gfx 层 (gfx.c)     Win32 窗口 + Direct2D + DirectWrite + WIC + 32bpp DIB
  ├─ UI 层  (ui.c)      书架 / 阅读器 / 侧栏 / 模态设置 / 命中区域 / 自绘控件
  ├─ Reader (reader.c)  打开图书、章节定位、分页 / 滚动、渲染、搜索、选区、标注、历史
  ├─ Layout (layout.c)  将章节段落排版成 IDWriteTextLayout，按列切片
  ├─ Store  (store.c)   配置 / 书架 / 单书状态读写，Lua 虚拟机与 API
  ├─ 格式层             epub.c / formats.c(TXT, MD, FB2) / html.c / zip_util.c / book.c
  └─ Lua 5.4 + miniz    静态链接（third_party/）
```

- **无外部依赖**：仅链接 Windows 自带 DLL（`d2d1`, `dwrite`, `windowscodecs`, `ole32`, `comdlg32`, `shell32` 等），Lua 与 miniz 源码直接编入 exe。
- **单进程单线程**：所有绘制、解析、Lua 执行都在 UI 线程；文件保存按 200ms 定时器去抖并仅在退出 / 空闲时落盘，不引入后台线程。
- **不透明自绘窗口**：使用无 `WS_CAPTION` 的 `WS_POPUP | WS_THICKFRAME | WS_SYSMENU | WS_MINIMIZEBOX | WS_MAXIMIZEBOX` + `WS_EX_APPWINDOW`，客户区完全自绘；`WM_NCCALCSIZE` 返回 0 去掉系统非客户区，因此 Windows 11 不会再额外绘制一行原生标题栏按钮（此前保留 `WS_OVERLAPPEDWINDOW` 会在自绘按钮上方叠加系统的最小化 / 最大化 / 关闭按钮），缩放边框、最大化、拖动贴靠、DWM 圆角与阴影由 `WS_THICKFRAME` + `WM_NCHITTEST` / `WM_GETMINMAXINFO` 保留。绘制仍通过 `ID2D1DCRenderTarget` + 32bpp DIB `BitBlt` 输出（Wine 兼容性考虑，避免依赖 DXGI swapchain）。

## 2. 源码模块

| 文件 | 职责 |
| --- | --- |
| `src/main.c` | 入口、DPI 感知、无原生标题栏的窗口创建、WndProc、快捷键匹配（`Ctrl/Alt/F1–F24`）、全局 action 分发（`app_do_action`）、导入对话框、拖放、主题应用（记录旧 / 新调色板触发过渡）、窗口标题；15 ms `TIMER_ANIM` 仅在 `ui_anim_tick` 报告有活动动画时请求重绘；**空闲内存回收**：200 ms `TIMER_ID` 检查 `UiState.last_dirty_ms / last_paint_ms`，界面停顿约 0.52 s 且无拖动时调用 `K32EmptyWorkingSet`（回退 `psapi!EmptyWorkingSet`）+ `GetProcessHeaps` / `HeapCompact`，并记录 `last_trim_ms` 避免重复；`app_open_book` / `app_back_to_library` 末尾立即回收一次 |
| `src/app.h` | 全局 `App` 结构体：Gfx、ReaderConfig、主题表、热键表、Lua 状态、数据目录、Book 数组、Reader、UiState、脏标记；调色板过渡状态（`pal_from/pal_target/pal_anim_start/pal_anim_active`） |
| `src/config.c/.h` | `ReaderConfig` 默认值（含 `first_line_indent = 1`）、浅/深/跟随系统判断、高亮色板、`ThemeDef` / `Hotkey` 结构 |
| `src/gfx.c/.h` | Direct2D / DirectWrite / WIC 初始化；文本布局缓存（`gfx_format`, `gfx_layout`）；带裁剪、省略号、换行的文字绘制；圆角矩形、描边、位图、线性渐变（`gfx_fill_vgradient`）与局部缩放变换（`gfx_set_transform`）；`font_line_metrics` 统一行距度量；`gfx_font_has_cjk`（`HasCharacter(中/文)`）与 `gfx_list_font_families`（枚举系统全部字体族，保存英文规范名 + 本地化显示名并按 CJK 优先排序）；`gfx_image_header_size`（WIC 仅读图片头尺寸，不解码像素） |
| `src/icons.c/.h` | 全部矢量图标（路径线段绘制，不依赖图标字体）：返回、书签、搜索、设置、帮助、窗口按钮、笔记等 |
| `src/util.c/.h` | 动态宽字符串缓冲 `WStrBuf`、UTF-8/UTF-16 与 GB18030 解码、宽路径文件读写、`path_*`、`log_msg`、FNV 哈希、时间与文本工具 |
| `src/book.h`, `src/book.c` | `Book` / `Chapter` / `Para` / `BookImage` / `TocEntry` / `Annotation` / `Bookmark` 数据模型（`Para.marker[6]`，`Para` 28 字节）；标注/书签增删查；`book_parse_file` 格式分发；解析 / 拆章后 `chapter_shrink_buffers` 收紧 `text` / `paras` / `runs` / `links` / `anchors` 倍增余量并收紧 `Book.chapters`；`book_fill_toc_from_chapters`；`book_title_from_path`；大文件后处理（`book_split_large_chapters`：超长段硬切、超大章分片与索引重映射；`book_update_metrics`：章节/全书权重缓存）；`BookImage` 不再常驻解码像素；内联图片（FB2 / 本地 HTML）保存编码字节，EPUB / CBZ 图片只保存 `zip_entry` 条目名与 WIC 探测的宽高并记录 LRU 帧号 `last_used`，`book_image_load_bytes` 显示时通过 `CreateFileMappingW` 只读映射图书文件、解压单个条目后立即解除映射，`book_add_image_zip` 注册条目引用；`Book.bitmap_bytes` 记录位图缓存；`book_resolve_href` 跨分片 / 容忍路径差异的锚点与目标解析 |
| `src/epub.c` | EPUB 2/3：`META-INF/container.xml` → OPF → spine / manifest / NCX / Nav；XHTML 章节清洗与解析；内嵌图片抽取；封面查找（`cover-image`, `meta name="cover"`, guide cover） |
| `src/html.c` | 宽松 HTML/XHTML 解析：块级标签映射为段落、标题、引用、列表、代码块、`pre`、`img`、`hr`；实体解码；`html_extract_metadata` 解析 `<title>` / author / description；用于单文件 HTML 与 EPUB 章节 |
| `src/formats.c` | TXT（编码探测、标题/作者行启发式、章节标题识别、自动分节）、Markdown（块级与行内解析）、FB2（XML 元数据、base64 图片、章节与 epigraph）解析器 |
| `src/markup.c/.h` | 轻量 XML/HTML 标记器、实体表与解码、标签名匹配辅助 |
| `src/zip_util.c/.h` | 基于 miniz 的 ZIP 读取封装：按名称取文件、枚举条目、解压到内存 |
| `src/layout.c/.h` | 段落到 `IDWriteTextLayout` 的样式映射与创建；`layout_para_prefix`（中文首行缩进前缀，按段落类型与字体缺失 CJK 情况处理）；字体缺少 CJK 时仅对 CJK 区段应用 `cjk_font` 回退的 `TextRange` 生成；行度量提取（缓冲区扩容重试）；列宽与每屏列数计算；`layout_chapter` 将段落按行切片放入列（分页）或单一无限列（滚动）；图片等比缩放计算 |
| `src/reader.c/.h` | 阅读器状态机：`reader_open/close`、布局构建与签名（含 `first_line_indent` 与完整字体名 FNV 哈希）、翻页 / 滚动 / 章节跳转、TOC 同步、基于缓存权重的 O(1) 进度与页数估算、防抖全文搜索（`reader_search_schedule/flush/tick`）、选区与标注创建、书签、历史后退、文本命中、`reader_image_bitmap`（图片首次显示时按需解压 / 懒解码，16 MB 位图缓存预算；`reader_bitmap_evict` 按帧保护当前页位图并在每帧末尾回收上一页位图）、`reader_draw`（页面切换 140 ms 柔和淡入）、工具栏浮条定位；全部章节偏移 ↔ 布局偏移换算包含首行缩进前缀 |
| `src/store.c/.h` | 数据目录解析与初始化（默认真便携 `<exe_dir>\data`，写入探测失败才回退 `%LOCALAPPDATA%\LeafRead`，`--data-dir` / `LEAFREAD_DATA_DIR` 优先）；`config.lua` / `library.lua` / `books/<id>.lua` 的读写（LoadScript Lua 沙箱 + 自定义序列化）；图书导入（拷贝副本、解析元数据、缓存封面）、移除；Lua VM 与 `leaf.*` API；事件派发 |
| `src/ui.c/.h` | 所有界面绘制与交互：书架（网格/列表/继续阅读/搜索/排序/移除确认；封面懒加载并由 `evict_covers_except` 释放滚出视口 / 被过滤掉的封面）、48 px 阅读器顶栏与侧栏四 Tab（顶栏放大镜为开关：搜索侧栏已打开且当前在搜索 Tab 时再次点击会关闭侧栏、释放搜索框焦点并取消按钮激活态）、设置模态（外观/排版，含“中文首行缩进”选项与滚动字体下拉）、笔记模态、帮助模态、toast、可拖动自绘滚动条（`ScrollGeom` 记录 8 个槽位几何，22 px 热区，支持点轨道跳转与 `SetCapture` 连续拖动；正文底部进度条同样支持拖动）、命中区域栈（滚动列表的行热区按视口裁剪，避免半截行遮挡表头 / 搜索框）、原生 EDIT 子窗口（搜索框与笔记框）；`ui_anim_tick` 驱动的轻动画状态（调色板过渡、模态缩放入场、侧栏滑入、Tab / 分段选择滑动 pill、hover 淡入、toast 上滑淡入淡出、视图切换全窗淡化）；`ui_render_now` 末尾记录 `last_paint_ms`；正文链接悬停手形光标与点击跳转 |
| `src/embedded_scripts.h` | 由 `tools/embed_assets.py` 从 `scripts/defaults.lua` 生成的字节数组 |
| `scripts/defaults.lua` | 11 套主题与 26 条默认快捷键绑定（内嵌） |
| `res/app.rc/.ico/.manifest` | 图标、版本资源、Per-Monitor V2 DPI 感知与 Win10/11 兼容性声明 |

第三方：`third_party/lua/`（Lua 5.4.7 源码，去掉 `lua.c` / `luac.c`）、`third_party/miniz/`（miniz 3.0.2 单文件）。

## 3. 渲染管线

1. **表面**：`Gfx` 持有 `ID2D1Factory`、`IDWriteFactory`、`IWICImagingFactory`、`ID2D1DCRenderTarget` 与一个与客户区等大的 32bpp DIB（`CreateDIBSection`）。每次重绘绑定 DIB 的 DC 后开始绘制，最后 `BitBlt` 到窗口 DC。
2. **DPI**：进程声明 Per-Monitor V2；`App.scale = dpi/96`，逻辑坐标换算通过 `UIF(a)` 宏与 `px_w/px_h`，窗口最小尺寸 960×640（逻辑像素）。
3. **主题调色板**：`app_apply_theme` 根据 `ThemeDef` 的 `bg/fg/primary` 与 effective dark 派生 `Palette`（panel、panel_alt、border、fg_muted、hover、accent_soft、selection、overlay 等），派生规则集中在 `config.c`。调色板变化时保留旧值并在 260 ms 内按缓出曲线插值（`palette_lerp` + `ui_render_now` 帧首推进），到目标后写回 `pal_target`；动画期间由 `TIMER_ANIM` 触发重绘，空闲不重绘。
4. **文本**：
   - 控件文字使用 `gfx_draw_text`：格式字符串缓存（族、字号、粗细、对齐、换行、省略号）+ `CreateTextLayout` 绘制；
   - 正文由 `layout_make_para_layout` 创建并长期缓存在 `Reader.pcache`（按段落索引，容量上限 64）；
   - 字体切换：`gfx_list_font_families` 枚举全部系统字体，配置存英文规范族名、UI 显示本地化族名；`layout_make_para_layout` 用 `gfx_font_has_cjk` 判断正文字体 / 等宽字体是否含中文字形，只有缺少 CJK 时才把 CJK 字符范围（含缩进前缀）覆盖为 `cjk_font`，纯西文字体仍用于英文、数字与标点；
   - 行距：优先用 `IDWriteFontCollection` 读取字体 `ascent/descent/lineGap` 得到基础行高，按比例换算出 `DWRITE_LINE_SPACING_METHOD_UNIFORM` 的 `lineSpacing` 与 `baseline`，避免 proportional 行距在部分环境（Wine）下度量与绘制不一致；取不到字体度量时退回默认可变行距。
   - 行度量 `layout_get_lines` 先用 `GetLineMetrics(NULL, 0, &n)` 探测，再以实际缓冲区（初始 64 行）循环调用，遇 `E_NOT_SUFFICIENT_BUFFER` 或返回数量超过容量时扩容重试，兼容不同 DirectWrite 实现。
5. **图标**：`icon_draw` 以纯几何线段 + 圆角连接绘制，不依赖字体或位图。
6. **位图**：解析 / 导入期插图与封面只保留来源引用或编码字节，`gfx_image_header_size` 用 `WICDecodeMetadataCacheOnDemand` 读尺寸而不解码像素。EPUB / CBZ 插图首次进入视口时，`reader_image_bitmap` 经 `book_image_load_bytes` 只读映射 ZIP、按条目解压出当前图片，再调用 `gfx_load_image_mem` 解码为 BGRA，立即创建 `ID2D1Bitmap` 并释放 BGRA 与压缩字节缓冲；映射视图当场解除，不把整本压缩包读入堆。若 `Book.bitmap_bytes + need > BOOK_BITMAP_BUDGET`（16 MB），`reader_bitmap_evict` 按 `last_used` 淘汰其它图片的 `im->bitmap`，但跳过本帧（`Reader.img_frame`）刚绘制过的图片；`reader_draw` 末尾再调用一次回收，翻页后上一页位图立刻释放。单页可见图片超过预算时仅临时软超限，不抖动重解码。

## 4. 排版模型（Layout）

- **段落模型**：解析器把每章转成有序 `Para` 列表：`kind`（P/H1–H4/QUOTE/LI/CODE/HR/IMAGE/CENTER）、`text`、`off`（在 `Chapter.text` 中的字符偏移，用于搜索、标注与位置恢复）、`marker`（列表符号）、`indent`、`image_idx`。
- **首行缩进**：`layout_para_prefix(ch, p, cfg)` 对满足条件（`cfg->first_line_indent`、`PARA_P`、非居中 / 右对齐、首字符非空白、段落含 CJK 字符）的正文段落前置 2 个 U+3000 全角空格，仅在生成 `IDWriteTextLayout` 的临时缓冲中生效，不改 `Chapter.text`。样式 run、CJK 回退范围、行度量 / 命中 / 选区 / 高亮 / 搜索范围以及 `reader_locate_off` / `reader_update_off_from_page` 的布局 ↔ 章节偏移换算统一加减该前缀长度 `pfx`。
- **列参数**：`Reader` 根据视口计算 `col_w/col_h/col_x0/col_y0`：
  - 分页模式：按 `cfg.columns` 与可用宽度决定每屏 1 或 2 列（自动模式宽屏两列），列间距 56；
  - 滚动模式：强制单列，最大宽度 820（漫画取可用宽），纵向无限。
- **切片**：`layout_chapter` 依次为每个段落创建 `IDWriteTextLayout`，用行度量方法把段落拆成 `LayoutSlice`（段落索引、起始行、行数、在列中的 y 与高度）。分页模式下当前列放不下时切换到下一列，因此长段落可跨页 / 跨列；图片与分隔线作为整块切片。
- **缓存**：`Reader.pcache` 只保留最近使用的段落布局（跨章节不清除，内容变化 / 章节切换时 `pcache_clear`）。
- **几何签名**：`reader_sig` 将字号、行距、段距、页边距、分栏、视图模式、对齐、`first_line_indent`、视口矩形、章节号与整串字体名（正文 / CJK 回退 / 等宽字体 FNV 哈希）成 32 位签名（`geom_sig`）；`reader_ensure_layout` 在签名或视口变化时重建布局，否则复用。布局重建后调用 `reader_touch_location` 同步 `Book.progress`，保证侧栏、页脚与书架一致。
- **定位与恢复**：章节内位置用 `Para.off + 行首相对偏移` 表示。分页模式由 `reader_locate_off` 找到目标段落所在列 / 页；滚动模式用段落 / 行度量计算 `scroll_y = 行顶 - 16` 并夹取到 `[0, scroll_h - col_h]`。滚动时 `reader_update_off_from_page` 根据视口首行反算 `off`。
- **大文件分片**：`book_parse_file` 在解析器返回成功后、置 `loaded = true` 前调用 `book_split_large_chapters`：
  - 对单段长度 `> LEAFREAD_MAX_PARA_CHARS`（12,000 字符）的段落，沿句末（优先）或空白/逗号等边界切成子段（保持原 `Chapter.text` 偏移，避免拆开代理对）；
  - 计算每章权重 `text_len + 260 × 图片数 + 80 × 分隔线数`，超过 `LEAFREAD_SPLIT_TARGET`（24,000）的章节按段落边界切成若干连续 `Chapter` 分片，切点可前移不超过约 40% 目标权重以贴近附近标题；后续分片标题追加“（续）”，`src` 复用原值；
  - 生成新章节数组时把 `Para.off`、`StyleRun`、`LinkRef`、`Anchor` 平移到各分片局部偏移，并用 `SplitMap` 重映射 `TocEntry`、`Book.last_chapter/last_off`、标注与书签（跨分片标注的结束位置夹取到首分片末尾）；
  - `book_resolve_href` 对带 `#anchor` 的链接优先在当前分片找锚点，找不到时遍历同 `src` 的其它分片；CBZ（`is_comic`）不拆分。
  - 解析完成后 `book_update_metrics` 一次性写入 `Chapter.weight`、`Chapter.weight_start`、`Book.total_weight`（最小权重 1），作为后续进度 / 页数 / 进度条定位的依据。
  - `LEAFREAD_MAX_CHAPTER_TEXT` 提升至 32,000,000 宽字符（约 64 MB），保证 20 MB 纯 ASCII 单文件在分片前不被 `chapter_flush_para` 截断。

## 5. 阅读器交互

- **分页**：`reader_next/prev` 在当前章换页；到边界时跨章节；进度由 `reader_progress` 使用缓存权重（`Chapter.weight_start` / `weight` / `Book.total_weight`）以 O(1) 计算全书百分比，`reader_page_info` 的估算总页数同样不再扫描全部段落；`reader_seek_fraction` 通过 `weight_start` 定位目标章节与章内比例。
- **滚动**：滚轮与 PageUp/Down / 方向键驱动 `reader_scroll_by`；每次滚动同步更新 `off`、`Book.progress` 与位置事件。滚动模式最大滚动量 `scroll_h - col_h` 来自布局得到的单列内容高度。
- **TOC 与书内链接**：EPUB 使用 NCX/Nav（含嵌套层级），其余格式由章节生成平铺 TOC。侧栏目录渲染为可折叠树：`toc_prepare_rows` 用栈 O(n) 生成可见行，父节点默认折叠，阅读位置变化时仅自动展开新的祖先链（`toc_last_active` 防止重复展开）；父级行绘制箭头，单击切换折叠并跳转，双击仅跳转并展开，“全部折叠 / 全部展开”批量切换。`toc_rows` 可见行热区裁剪到列表视口内。点击后 `reader_toc_jump` 解析 `href` / 章节索引并跳转，当前条目通过 `reader_toc_active_index` 高亮并滚到视野内。正文中的目录 / 脚注 / 交叉引用链接：`ui_on_lbutton_down` 在启动拖选前先调用 `reader_link_at` 命中当前段落偏移的 `LinkRef`，命中则清选区并 `reader_activate_href`（`#anchor` 页内 / 跨分片锚点定位，带路径的 href 经 `book_resolve_href` 解析，外部 http(s)/mailto 交给系统浏览器），未命中才进入拖选；`update_hover` 命中链接时切换手形光标。
- **搜索**：`reader_search_update` 在 `Chapter.text` 上做大小写不敏感的子串扫描（上限 200 条），生成上下文片段 `SearchResult`；侧栏结果显示匹配统计行（“找到 N 处匹配” / “已列出前 200 处匹配”），每条卡片用章节标签 + 上下文 + 主题色药丸高亮关键词（`find_ci_w` 在片段中定位，药丸右侧继续显示匹配后的片段）；结果点击调用 `reader_go_to`，命中范围记录在 `search_hl_chapter/start/end`，由 `draw_range_rects` 使用 `IDWriteTextRange` 的矩形范围绘制正文底色。搜索框输入不直接触发全量扫描：`ui.c` 调用 `reader_search_schedule` 记录 `pending_query` 与到期时间（+140 ms），主循环 200 ms `WM_TIMER` 调用 `reader_search_tick` 到期执行；按回车时 `__reader_search_enter` 先 `reader_search_flush` 立即执行。切书 / `reader_init` 会清空 pending 状态。
- **选区与标注**：鼠标按下 / 拖动通过 `reader_hit`（DirectWrite `HitTestPoint`）映射到段落字符偏移，`reader_selection_rect`（`HitTestTextRange`）计算浮动工具条位置。工具条支持复制、5 色高亮、笔记、删除；标注保存在 `Book.anns`。
- **书签**：保存章节、偏移、时间与 34 字上下文摘要；同位置再次 Ctrl+D 或书签列表操作可移除。
- **历史**：`reader_go_to` 记录 (chapter, off) 栈（最多 64），`reader_history_back` 回退。

## 6. 存储与生命周期

- **数据目录解析**（`store_init`）：`--data-dir` > 环境变量 `LEAFREAD_DATA_DIR` > 默认便携目录 `<exe_dir>\data` > 回退 `%LOCALAPPDATA%\LeafRead`。默认路径先 `ensure_dir_w` 并用 `FILE_FLAG_DELETE_ON_CLOSE` 临时文件做写入探测；仅当探测失败（如安装于只读目录）才置 `App.data_fallback = true` 并回退，启动后主窗口用 toast 提示，日志记录实际目录。不再检查 `portable.flag`。
- 所有磁盘文件为 UTF-8 Lua 表（`return { ... }`），加载时通过内嵌 Lua 虚拟机在受限环境中 `load` + `pcall` 执行（数据目录位于用户可写区）；保存由 `store.c` 手工格式化（转义字符串）。
- **延迟写盘**：`config_dirty` / `library_dirty` / `book_dirty` 带时间戳，200ms 定时器在超过约 550ms 无新变更时写盘；退出时 `store_flush(a, true)` 强制落盘。
- **导入流程**：读取用户文件 → 拷贝到 `library/<id>.<ext>` → `book_parse_file` 解析元数据与生成内容（包含大文件拆分与权重缓存；用于封面 / 标题）→ 保存封面 `.cov` → `book_free_content` 保留轻量元数据加入书架 → 延迟写 `library.lua`。打开图书时按需重新解析（同样经过拆分 / 权重后处理），关闭时释放章节正文与图片。`store_load_book_state` 在打开解析前把上次位置 / 标注 / 书签读入 `Book`，因此 `book_split_large_chapters` 也会对这些旧索引做一次重映射。
- **单书会话语义**：同一时间只打开一本书；`reader_close` 保存位置与标注 / 书签后释放内容；`Storage` 中保留 `last_chapter/last_off/progress`。

## 7. Lua 集成

- `store_init` 创建 `lua_State`，打开标准库，注册全局 `leaf` 表（见 `LUA_API.md`）。
- 先执行内嵌的 `defaults.lua`（主题与快捷键），再执行数据目录下 `scripts/user.lua`（覆盖同名主题、同 chord 快捷键、追加事件回调）。
- Lua 错误只记录到 `leafread.log`，不阻断界面启动。
- 事件派发 `store_emit` 将 C 参数按格式串（`s` UTF-8 字符串、`w` UTF-16 宽串、`d` 数字、`i` 整数）转为 Lua 值并依次调用 `leaf.on(event, fn)` 注册的回调。

## 8. 测试与样例

- `samples/` 提供 6 本自包含样例书（EPUB/TXT/Markdown/HTML/FB2/CBZ）与图片，均由 `tools/make_samples.py` 生成，可用于手动回归。
- 开发中采用 Wine 6 + Xvfb + xdotool 做界面与交互回归，截图保存在 `screenshots/`。已在 Wine 中验证：书内目录 / 锚点链接跳转（直接调用链接目标激活）、字体列表枚举与切换（Noto Sans CJK SC → Noto Serif CJK SC 实际改变渲染并写入 `config.lua`）、首行缩进渲染与开关、调色板 / 面板 / 侧栏 / toast / 视图过渡；本轮进一步实测了 `←` / `→` 翻页、滚轮向下向后翻页、可折叠目录树（默认折叠、点击展开 + 跳转、全部折叠）、目录 / 搜索 / 字体下拉滚动条拖动、底部进度条拖动跳转、搜索关键词药丸高亮与数量行、设置弹窗圆角、48 px 顶栏。
- 已知 Wine 不可测部分：`HitTestPoint` / `HitTestTextRange`（拖选、命中高亮、搜索底色、浮动条定位）返回 `E_NOTIMPL`；代码按 Windows DirectWrite 正规行为编写并处理了 `E_NOT_SUFFICIENT_BUFFER` 探测返回值。