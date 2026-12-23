-- 拾叶阅读 / LeafRead 默认脚本（内嵌于可执行文件）
-- 用户可在数据目录的 scripts/user.lua 中覆盖主题、快捷键与事件钩子。

leaf.define_theme{
  id = "default", name = "晨叶",
  light = { bg = "#ffffff", fg = "#171717", primary = "#2f6f57" },
  dark  = { bg = "#1e1f1e", fg = "#e7e5df", primary = "#8cc7a9" },
}
leaf.define_theme{
  id = "gray", name = "素灰",
  light = { bg = "#e0e0e0", fg = "#222222", primary = "#4488cc" },
  dark  = { bg = "#444444", fg = "#c6c6c6", primary = "#88ccee" },
}
leaf.define_theme{
  id = "sepia", name = "羊皮纸",
  light = { bg = "#f1e8d0", fg = "#5b4636", primary = "#008b8b" },
  dark  = { bg = "#342e25", fg = "#ffd595", primary = "#48d1cc" },
}
leaf.define_theme{
  id = "grass", name = "草野",
  light = { bg = "#d7dbbd", fg = "#232c16", primary = "#177b4d" },
  dark  = { bg = "#333627", fg = "#d8deba", primary = "#a6d608" },
}
leaf.define_theme{
  id = "cherry", name = "樱桃",
  light = { bg = "#f0d1d5", fg = "#4e1609", primary = "#de3838" },
  dark  = { bg = "#462f32", fg = "#e5c4c8", primary = "#ff646e" },
}
leaf.define_theme{
  id = "sky", name = "晴空",
  light = { bg = "#cedef5", fg = "#262d48", primary = "#2d53e5" },
  dark  = { bg = "#282e47", fg = "#babee1", primary = "#ff646e" },
}
leaf.define_theme{
  id = "solarized", name = "日光",
  light = { bg = "#fdf6e3", fg = "#586e75", primary = "#268bd2" },
  dark  = { bg = "#002b36", fg = "#93a1a1", primary = "#268bd2" },
}
leaf.define_theme{
  id = "gruvbox", name = "复古",
  light = { bg = "#fbf1c7", fg = "#3c3836", primary = "#076678" },
  dark  = { bg = "#282828", fg = "#ebdbb2", primary = "#83a598" },
}
leaf.define_theme{
  id = "nord", name = "北境",
  light = { bg = "#eceff4", fg = "#2e3440", primary = "#5e81ac" },
  dark  = { bg = "#2e3440", fg = "#d8dee9", primary = "#88c0d0" },
}
leaf.define_theme{
  id = "contrast", name = "高对比",
  light = { bg = "#ffffff", fg = "#000000", primary = "#4488cc" },
  dark  = { bg = "#000000", fg = "#ffffff", primary = "#88ccee" },
}
leaf.define_theme{
  id = "sunset", name = "晚霞",
  light = { bg = "#fff7f0", fg = "#423126", primary = "#fe6b64" },
  dark  = { bg = "#3c2b25", fg = "#f6e1d7", primary = "#ff9c94" },
}

-- 快捷键：动作名由 C 端实现，说明文字用于帮助面板
leaf.bind("Ctrl+O", "import", "导入图书")
leaf.bind("Ctrl+F", "search", "在当前视图中搜索")
leaf.bind("Ctrl+B", "toggle_sidebar", "显示 / 隐藏阅读侧栏")
leaf.bind("Ctrl+D", "toggle_bookmark", "添加 / 移除书签")
leaf.bind("Ctrl+,", "settings", "打开阅读设置")
leaf.bind("F1", "help", "快捷键与操作帮助")
leaf.bind("Esc", "escape", "关闭面板 / 取消选择 / 返回")
leaf.bind("Alt+Left", "back", "返回书架")
leaf.bind("Ctrl+W", "back", "返回书架")
leaf.bind("Left", "prev_page", "上一页（滚动模式下向上滚动）")
leaf.bind("PageUp", "prev_page", "上一页（滚动模式下向上滚动）")
leaf.bind("Up", "prev_page", "上一页（滚动模式下向上滚动）")
leaf.bind("Right", "next_page", "下一页（滚动模式下向下滚动）")
leaf.bind("PageDown", "next_page", "下一页（滚动模式下向下滚动）")
leaf.bind("Down", "next_page", "下一页（滚动模式下向下滚动）")
leaf.bind("Space", "next_page", "下一页")
leaf.bind("Shift+Space", "prev_page", "上一页")
leaf.bind("Home", "chapter_start", "跳到本章开头")
leaf.bind("End", "chapter_end", "跳到本章末尾")
leaf.bind("Ctrl+Home", "book_start", "跳到全书开头")
leaf.bind("Ctrl+End", "book_end", "跳到全书末尾")
leaf.bind("=", "font_inc", "增大正文字号")
leaf.bind("+", "font_inc", "增大正文字号")
leaf.bind(",", "settings", "打开阅读设置")
leaf.bind("-", "font_dec", "减小正文字号")
leaf.bind("0", "font_reset", "恢复默认字号")