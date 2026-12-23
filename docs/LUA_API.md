# LeafRead Lua 脚本 API

LeafRead 内嵌 Lua 5.4.7，用于在不重新编译程序的前提下定制：

1. 阅读主题（配色）；
2. 快捷键绑定（覆盖默认 chord 或追加新 chord）；
3. 事件钩子（打开 / 关闭图书、位置变化、主题切换）；
4. 轻量提示与日志。

脚本加载顺序（启动时在 `store_init` 中执行）：

1. 内嵌的 `scripts/defaults.lua`：定义 11 套内置主题与 26 条默认快捷键。
2. 数据目录下 `scripts/user.lua`（若不存在会自动生成带注释的模板）：可覆盖同名主题、同 chord 的快捷键，并注册事件回调。

Lua 错误只会写入 `<data-dir>/leafread.log`（前缀 `lua error`），不会阻止程序启动。修改 `scripts/defaults.lua` 后需运行 `python3 tools/embed_assets.py && make -j` 重新生成内嵌数据；修改 `user.lua` 只需重启程序。

示例：

```lua
-- 覆盖内置“晨叶”主题为自定义配色
leaf.define_theme{
  id = "default", name = "晨叶",
  light = { bg = "#fbfaf6", fg = "#1c1b18", primary = "#2f6f57" },
  dark  = { bg = "#1c1d1b", fg = "#e6e3da", primary = "#8cc7a9" },
}

-- 追加新主题（外观设置里会多出一张卡片）
leaf.define_theme{
  id = "mint", name = "薄荷",
  light = { bg = "#f4faf6", fg = "#1c2a24", primary = "#2e8b62" },
  dark  = { bg = "#16211c", fg = "#dcebe3", primary = "#7fd1ad" },
}

-- 覆盖默认快捷键：同 chord 直接替换动作与说明
leaf.bind("Ctrl+Shift+B", "toggle_sidebar", "切换侧栏")

-- 事件钩子
leaf.on("book_open", function(title, author, progress)
  leaf.toast("开始阅读：" .. tostring(title))
  leaf.log("opened " .. tostring(title) .. " by " .. tostring(author))
end)
```

---

## 1. `leaf.define_theme(spec)`

定义或覆盖一套主题（按 `id` 匹配）。主题总数上限 32 套（含内置 11 套）。

| 字段 | 类型 | 说明 |
| --- | --- | --- |
| `id` | string | 主题唯一标识，最长 23 字节；与内置主题同 `id` 时覆盖之 |
| `name` | string | 设置面板展示名称（UTF-8） |
| `light` | table | 浅色配色，键：`bg`、`fg`、`primary`（可选别名 `accent`） |
| `dark` | table | 深色配色，键同上 |

颜色值支持两种写法：

- 十六进制字符串：`"#rrggbb"`（必须是 6 位，可带 `#`；不支持 3 位缩写与透明度）；
- 数值表：`{ r = 0..255, g = 0..255, b = 0..255 }`（也接受 0..1 浮点）。`a` 会被忽略。

只有 `bg` / `fg` / `primary` 三个基色由脚本提供，其余界面颜色（面板、边框、悬停、柔和高亮、选区、遮罩等）由 `app_apply_theme` 自动派生。若 `light` 或 `dark` 缺少必要字段，该模式会退回默认晨叶配色。定义后可在 设置 → 外观 → 阅读主题 中选择；选择结果持久化到 `config.lua` 的 `theme` 字段。

内置主题 `id` 一览：`default`（晨叶）、`gray`（素灰）、`sepia`（羊皮纸）、`nord`（北境）、`grass`（草野）、`cherry`（樱桃）、`sky`（晴空）、`solarized`（日光）、`gruvbox`（复古）、`contrast`（高对比）、`sunset`（晚霞）。

## 2. `leaf.bind(chord, action, [desc])`

注册 / 覆盖快捷键。热键在 `WM_KEYDOWN` 中按 chord 字符串匹配（忽略大小写）。最多 64 条（含默认）。

| 参数 | 说明 |
| --- | --- |
| `chord` | 形如 `"Ctrl+Shift+B"`、`"Alt+Left"`、`"F1"`、`"Ctrl+,"`、`"Space"`。修饰键顺序建议 `Ctrl+Alt+Shift`，基础键区分大小写敏感字符（如 `,` 对应 `Ctrl+,`，`=` 与 `+` 分开识别） |
| `action` | 内置动作名（见下表） |
| `desc` | 可选，帮助面板中显示的中文说明；省略时沿用已有说明或 chord 本身 |

支持的键名：`A`–`Z`、`0`–`9`、`F1`–`F24`、`Space`、`Left`、`Right`、`Up`、`Down`、`PageUp`、`PageDown`、`Home`、`End`、`Esc`、`Enter`、`Tab`、`Backspace`、`Delete`、`Insert`，以及 OEM 标点 `, . = - ; / \` [ \ ] '`（配合 Shift 时为 `< > + _ : ? ~ { | } "`）。

| action | 行为 |
| --- | --- |
| `import` | 打开文件对话框导入图书 |
| `search` | 书架：聚焦书架搜索框；阅读器：展开侧栏“搜索”Tab 并聚焦搜索框 |
| `toggle_sidebar` | 显示 / 隐藏阅读侧栏 |
| `toggle_bookmark` | 在当前阅读位置添加 / 移除书签 |
| `settings` | 打开阅读设置模态 |
| `help` | 打开快捷键与操作帮助 |
| `escape` | 依次关闭排序菜单 / 字体下拉 / 输入焦点 / 选区；阅读器内无上述状态时返回书架 |
| `back` | 返回书架（阅读器中） |
| `prev_page` | 上一页；滚动模式下向上滚动一屏（约 86% 视口高度） |
| `next_page` | 下一页；滚动模式下向下滚动一屏 |
| `chapter_start` / `chapter_end` | 跳到本章开头 / 末尾 |
| `book_start` / `book_end` | 跳到全书开头 / 末尾 |
| `font_inc` / `font_dec` / `font_reset` | 增大 / 减小正文字号（步长 1，范围 12–36）/ 恢复默认 19 |
| `history_back` | 阅读历史后退（默认未绑定，可自行 `leaf.bind("Alt+Left", "history_back", "后退")`；此时原“返回书架”的 Alt+Left 会被覆盖） |

注意：若在输入框（搜索、笔记）获得焦点时，除 `Ctrl/Alt/F1–F24` 之外的按键会优先交给原生 EDIT 处理；`Ctrl+O`、`Ctrl+F` 等仍按热键表触发。

## 3. `leaf.on(event, fn)`

为事件追加回调函数（同一事件可注册多个，按注册顺序调用）。事件由 C 端 `store_emit` 派发，所有宽字符串参数在传入 Lua 前转为 UTF-8。

| 事件 | 回调参数 | 触发时机 |
| --- | --- | --- |
| `book_open` | `title`(string), `author`(string), `progress`(number 0..1) | 阅读器成功打开一本图书后 |
| `book_close` | `book_id`(string) | 关闭图书返回书架 / 退出释放前 |
| `location_change` | `chapter`(integer), `offset`(integer), `progress`(number 0..1) | 翻页、滚动、跳转、搜索定位等改变阅读位置后（约 120ms 节流） |
| `theme_change` | `theme_id`(string), `mode`(string `"light"`/`"dark"`) | 应用主题或浅 / 深 / 跟随系统切换后 |

回调抛错会被 `pcall` 捕获并写入日志，不影响主流程；不要在回调里执行长时间阻塞操作（运行在 UI 线程）。

## 4. `leaf.toast(message)` / `leaf.log(message)`

- `leaf.toast(str)`：在窗口底部显示一条约 2 秒的轻提示（UTF-8）。
- `leaf.log(str)`：向 `<data-dir>/leafread.log` 追加 `[lua] ...` 日志。

## 5. `leaf.get_config()`

返回当前运行配置的只读副本表（修改它不会写回配置）：

```lua
{
  theme = "default",          -- string, 主题 id
  theme_mode = 0,             -- 0 浅色 / 1 深色 / 2 跟随系统
  font = "Microsoft YaHei UI",-- string, 正文字体名
  font_size = 19.0,           -- number
  line_height = 1.7,          -- number
  para_spacing = 0.65,        -- number
  margin = 56.0,              -- number
  columns = 0,                -- 0 自动 / 1 单栏 / 2 双栏
  view_mode = 0,              -- 0 分页 / 1 滚动
  justify = 1,                -- 1 两端对齐 / 0 左对齐
  first_line_indent = 1,      -- 1 中文正文首行缩进两字 / 0 关闭
  sidebar_visible = true,     -- boolean
  library_view = 0,           -- 0 网格 / 1 列表
  library_sort = 0,           -- 0 最近阅读 / 1 导入时间 / 2 书名 / 3 作者
}
```

## 6. `leaf.version()`

返回版本号字符串（当前为 `"0.1.0"`）。

## 7. `config.lua` 与持久化数据

Lua 脚本只负责主题 / 快捷键 / 事件；阅读设置与书架数据由程序写入数据目录的 Lua 表文件，也可以在程序退出后手工编辑：

- `config.lua`：`return { theme=..., theme_mode=..., font=..., font_size=..., line_height=..., para_spacing=..., margin=..., columns=..., view_mode=..., justify=..., first_line_indent=..., sidebar_visible=..., library_view=..., library_sort=..., win_w=..., win_h=... }`
- `library.lua`：`return { books = { { id, format, file, title, author, language, publisher, description, added_at, opened_at, progress, last_chapter, last_off, is_comic }, ... } }`
- `books/<id>.lua`：`return { annotations = {...}, bookmarks = {...}, next_ann_id = n, next_bm_id = n }`（阅读位置、进度与上次章节保存在 `library.lua` 的对应书目记录中）

`scripts/user.lua` 模板（首次启动自动生成）：

```lua
-- 拾叶阅读用户脚本：可在此覆盖主题、快捷键与事件钩子。
-- 示例：
-- leaf.bind("Ctrl+Shift+B", "toggle_sidebar", "切换侧栏")
-- leaf.define_theme{ id="mint", name="薄荷",
--   light={ bg="#f4faf6", fg="#1c2a24", primary="#2e8b62" },
--   dark ={ bg="#16211c", fg="#dcebe3", primary="#7fd1ad" } }
-- leaf.on("book_open", function(title) leaf.log("opened: " .. tostring(title)) end)
```

## 8. 限制

- 主题配色字段仅 `bg/fg/primary`，不能单独改圆角、间距或图标；
- 不支持热加载：修改 `user.lua` 后需重启应用；
- 没有文件系统 / 网络 / 进程访问的专用 API（Lua 标准库的 `io`、`os` 可用，但请自行保证安全；程序不会替你隔离它们）；
- 回调运行在 UI 线程，`location_change` 在滚动时高频触发（已做 120ms 节流），避免在回调里做重活。