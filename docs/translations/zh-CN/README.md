# Linux ports

[English](../../../README.md) · [繁體中文](../zh-TW/README.md)

> 本文件译自英文版 [README.md](../../../README.md)，内容以英文版为准。

把现有的 Linux 软件移植到 [WireOS](https://github.com/wireos-dev/wireos)
的 ports，仿照 FreeBSD 的 ports。一个 port 不包含软件本身：它指明要获取的
upstream 仓库和 commit，并存放 patch 以及新增的文件，让该软件成为
[ViewWire](https://github.com/wireos-dev/viewwire) app，也就是向 display
发送 scene graph 而不是像素的 app。

目前还没有任何 port。计划中的第一个是
[st](https://st.suckless.org)，一个不使用 toolkit 的终端模拟器；之后是
GTK 4，然后是 [Ghostty](https://ghostty.org)。

## 目录结构

每个 port 是一个以软件命名的目录：

| 路径 | 内容 |
|---|---|
| `NAME/port.toml` | upstream 仓库、commit、源代码的 SHA-256、许可证，以及依赖 |
| `NAME/patches/` | 对 upstream 源代码的修改，是 `git format-patch` 生成的 patch series |
| `NAME/files/` | 整个新增到源代码中的文件 |
| `NAME/README.md` | 这个 port 改了什么，以及原因 |

upstream 的源代码不会 commit 到这里。它会被获取到 WireOS 的 `out/`
目录，在那里应用 patch 并构建。

## 许可证

这里的 recipe 和新写的文件采用 MIT 许可证，见 [LICENSE](../../../LICENSE)。
patch 是它所修改的软件的衍生作品，适用该软件的许可证，许可证名称记在
`port.toml` 中。
