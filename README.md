# 拾叶阅读 LeafRead

Windows 11 原生桌面阅读器，使用 C（内嵌 Lua 5.4）编写，单个 `LeafRead.exe`、默认便携。外观与基础阅读体验参考 [Readest](https://github.com/readest/readest)，专注 **EPUB / TXT / Markdown**。

![阅读界面](screenshots/02-reader-light.png)

## 下载运行

直接运行 [`dist/LeafRead.exe`](dist/LeafRead.exe)（x64，约 0.7 MB，无需安装）。

- 默认真便携：数据目录在 exe 同级的 `data\`，整个文件夹可随 exe 一起拷贝
- 也可用 `--data-dir D:\MyData` 指定数据目录

## 主要特性

- **阅读**：分页 / 连续滚动、单栏 / 双栏 / 自动分栏、字号 / 行距 / 段距 / 页边距 / 对齐、中文首行缩进、11 套主题（浅色 / 深色 / 跟随系统）
- **EPUB**：EPUB 2/3、嵌套可折叠目录树、书内链接与脚注、章节图片按需只读映射加载、按帧保护 LRU 位图缓存（16 MB 预算）
- **TXT / Markdown**：编码探测、自动分节、Markdown 块级与行内解析
- **交互**：滚轮向下向后翻页、`←` / `→` 翻页、所有滚动条与底部进度条可拖动、全书搜索（关键词药丸高亮）、标注与书签
- **界面**：48 px 自绘标题栏、圆角弹窗、轻量动画、矢量图标
- **可定制**：主题、快捷键、事件钩子可通过 `data\scripts\user.lua` 扩展

## 构建

Linux 下使用 mingw-w64 交叉编译：

```bash
make -j4        # 生成 dist/LeafRead.exe
```

依赖：`x86_64-w64-mingw32-gcc`、`make`、`python3`。Lua 5.4 与 miniz 已内嵌在 `third_party/`，无其他运行时依赖。

## 文档

- [详细说明](docs/README.md)
- [架构说明](docs/ARCHITECTURE.md)
- [Lua 脚本 API](docs/LUA_API.md)
- [第三方组件与许可](docs/THIRD_PARTY.md)

## 许可

[MIT](LICENSE)