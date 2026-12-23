# 第三方组件与许可

LeafRead 自身代码（`src/`、`scripts/defaults.lua`、`tools/`、`res/` 与文档）为独立原创实现，以 MIT 许可证发布。

项目**没有**复制或链接 [Readest](https://github.com/readest/readest) 的源代码、美术资源、字体或商标；Readest 仅作为外观与阅读交互设计的参考（Readest 为 AGPL-3.0 项目，本项目与其代码库无包含或派生关系）。界面中使用的名称“拾叶阅读 / LeafRead”与叶片图标为项目自有设计。

程序不随安装包分发第三方字体：界面与正文使用目标系统已安装的字体（Windows 11 上的微软雅黑 UI、等线、宋体等），通过 DirectWrite 按名称选择。

## 1. Lua 5.4.7

- 位置：`third_party/lua/`（去掉了独立的 `lua.c`、`luac.c` 解释器入口，其余源码与头文件保持上游一致）
- 版本：Lua 5.4.7（`LUA_VERSION_RELEASE "7"`）
- 用途：内嵌脚本运行时，执行 `scripts/defaults.lua` 与用户数据目录的 `scripts/user.lua`
- 许可：MIT License

```
Copyright (C) 1994-2024 Lua.org, PUC-Rio.

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in
all copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN
THE SOFTWARE.
```

## 2. miniz 3.0.2

- 位置：`third_party/miniz/`（`miniz.c`、`miniz.h`、`LICENSE`）
- 版本：miniz 3.0.2 单文件版
- 用途：ZIP 容器读取（EPUB / CBZ）解压实现
- 许可：MIT License（`third_party/miniz/LICENSE` 原文）

```
Copyright 2013-2014 RAD Game Tools and Valve Software
Copyright 2010-2014 Rich Geldreich and Tenacious Software LLC

All Rights Reserved.

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in
all copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN
THE SOFTWARE.
```

## 3. 系统组件（Microsoft Windows）

仅通过系统导入库链接，运行时不随程序分发 DLL：

- Direct2D（`d2d1`）、DirectWrite（`dwrite`）、Windows Imaging Component（`windowscodecs`）
- Win32 / COM：`user32`、`gdi32`、`kernel32`、`ole32`、`uuid`、`shlwapi`、`shell32`、`comdlg32`、`advapi32`

## 4. 开发与测试工具（不随产物分发）

- **mingw-w64**（GCC 交叉编译工具链）：构建 `LeafRead.exe`；运行时依赖仅为静态链接的 libgcc 片段与 msvcrt。
- **Python 3 + Pillow**：`tools/make_samples.py` 生成示例书与插画、`tools/make_icon.py` 生成 `res/app.ico`。只在开发时使用，不进入 exe。
- **Wine 6 / Xvfb / xdotool / ImageMagick**：仅用于 Linux 环境下的界面回归与截图，不随程序分发。

## 5. 示例与截图

- `samples/` 中的 6 本示例书及插图由 `tools/make_samples.py` 现场生成，为测试用虚构内容。
- `screenshots/` 中的截图均为本程序在 Wine 6 环境下实际运行的窗口截取（`import` 截图后按窗口区域裁剪），不含其他软件界面。
- `docs/icon_preview.png` 为 `res/app.ico` 的预览图，由项目自带图标生成脚本渲染。

## 6. 许可摘要

| 组件 | 许可 | 是否随 exe 分发 |
| --- | --- | --- |
| LeafRead 原创代码 | MIT | 是（编译进 exe） |
| Lua 5.4.7 | MIT | 是（静态编入 exe） |
| miniz 3.0.2 | MIT | 是（静态编入 exe） |
| Windows 系统 DLL | Microsoft 系统许可 | 否（调用系统自带） |