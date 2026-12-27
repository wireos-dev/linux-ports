# Linux ports

[English](../../../README.md) · [简体中文](../zh-CN/README.md)

> 本文件譯自英文版 [README.md](../../../README.md)，內容以英文版為準。

把既有的 Linux 軟體移植到 [WireOS](https://github.com/wireos-dev/wireos)
的 ports，仿照 FreeBSD 的 ports。一個 port 不含軟體本身：它指明要抓取的
upstream repository 和 commit，並存放 patch 以及新增的檔案，讓該軟體成為
[ViewWire](https://github.com/wireos-dev/viewwire) app，也就是送出 scene
graph 而不是像素給 display 的 app。

目前還沒有任何 port。計畫中的第一個是
[st](https://st.suckless.org)，一個不使用 toolkit 的終端機模擬器；之後是
GTK 4，再來是 [Ghostty](https://ghostty.org)。

## 目錄結構

每個 port 是一個以軟體命名的目錄：

| 路徑 | 內容 |
|---|---|
| `NAME/port.toml` | upstream repository、commit、原始碼的 SHA-256、授權，以及相依套件 |
| `NAME/patches/` | 對 upstream 原始碼的修改，是 `git format-patch` 產生的 patch series |
| `NAME/files/` | 整個新增到原始碼中的檔案 |
| `NAME/README.md` | 這個 port 改了什麼，以及原因 |

upstream 的原始碼不會 commit 到這裡。它會被抓取到 WireOS 的 `out/`
目錄，在那裡套用 patch 並建置。

## 授權

這裡的 recipe 和新寫的檔案採用 MIT 授權，見 [LICENSE](../../../LICENSE)。
patch 是它所修改的軟體的衍生著作，適用該軟體的授權，授權名稱記在
`port.toml` 中。
