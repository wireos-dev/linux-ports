# Linux ports

[English](../../../README.md) · [简体中文](../zh-CN/README.md)

> 本文件譯自英文版 [README.md](../../../README.md)，內容以英文版為準。

把既有的 Linux 軟體移植到 [WireOS](https://github.com/wireos-dev/wireos)
的 ports，仿照 FreeBSD 的 ports。一個 port 不含軟體本身：它指明要抓取的
upstream repository 和 commit，並存放 patch 以及新增的檔案，讓該軟體成為
[ViewWire](https://github.com/wireos-dev/viewwire) app，也就是送出 scene
graph 而不是像素給 display 的 app。

## Ports

| Port | Upstream | 狀態 |
|---|---|---|
| [ghostty](../../../ports/ghostty/README.md) | [Ghostty](https://ghostty.org) 的終端機核心 libghostty-vt | 已是 ViewWire app：libghostty-vt 加上這個 port 自己以 layer 組成的 front end，取代 Ghostty 的 GTK app 和 OpenGL renderer，並在 app 的 sandbox 中執行 shell。尚無選取、剪貼簿、指標和向上捲動。WireOS 把它當作 Terminal 啟動 |
| [st](../../../ports/st/README.md) | [st](https://st.suckless.org)，一個不使用 toolkit 的終端機模擬器 | 已是 ViewWire app：以 layer 組成的 front end 取代 X11 的 front end，並在 app 的 sandbox 中執行 shell。尚無選取、剪貼簿和指標。保留作為參考用的 port |

之後是 GTK 4。

## 目錄結構

port 在這裡的名稱就是單純的 `st`，`scripts/port.sh` 用的就是它。從
repository 之外，要連同 repository 一起指名：`linux-ports/st`。WireOS 在
registry 和 `scripts/make-ports.sh linux-ports/st` 中都這樣稱呼它，為它產生
的東西也放在這個名稱之下，所以另一個 ports repository 可以有自己的 `st`。

每個 port 是 `ports/` 底下一個以軟體命名的目錄。port 獨占這個目錄，與共用
的部分分開，即使有上百個 port 也不會塞滿 repository 的最上層；這也為日後
像 FreeBSD ports 那樣的分類（`x11/st`）留下空間，目前還沒有使用分類。

| 路徑 | 內容 |
|---|---|
| `ports/NAME/port.toml` | upstream repository、commit、原始碼的 SHA-256、授權，以及摘要 |
| `ports/NAME/patches/` | 對 upstream 既有檔案的修改，是 `git format-patch` 產生的 patch series |
| `ports/NAME/files/` | upstream 沒有的檔案，整個新增到原始碼中 |
| `ports/NAME/Containerfile` | 這個 port 用來建置和執行的 container image，可省略：`build` 和 `runtime` 兩個 stage，都以 base image 為基礎 |
| `ports/NAME/scripts/build.sh` | 這個 port 的 build recipe，可省略 |
| `ports/NAME/README.md` | 這個 port 改了什麼，以及原因 |
| `ports/NAME/settings.json` | port 的設定的宣告，可省略：WireOS 的 Settings app 顯示什麼，以及 launcher service 如何把設定寫進 port 自己的設定檔。它會被複製到匯出的 image 的 `manifest.toml` 旁邊，由 WireOS 檢查（[WireOS 的 design decision 31](https://github.com/wireos-dev/wireos/blob/main/docs/design-decisions.md)） |
| `ports/NAME/decisions.md` | 只關於這個 port 的決定，連同考慮過的其他做法與理由；有決定時才有 |

其餘是機制本身：

| 路徑 | 內容 |
|---|---|
| `scripts/port.sh` | 處理單一 port：`fetch`、`patch`、`save`、`status`、`image`、`build`、`rebase`、`new`，以及下文提到的其他子命令。每個子命令是 `scripts/lib/` 中的一個檔案 |
| `lib/` | port 共用的東西。`lib/viewwire-c` 是給以 C 撰寫的 port 使用的 ViewWire protocol：message 是在建置 port 時由 ViewWire 的 `.proto` 檔產生的。`lib/wireos-c` 是給 C port 使用的 WireOS system channel，用於 app 的選單和設定 |
| `base/` | 每個 port 的 image 共同的 base image：`base.toml` 以 image 的 digest 和 snapshot 的時間固定 Debian 的版本，`Containerfile` 用來建置它 |
| `scripts/rootfs.sh` | 把 image 的封存檔做成目錄中的 root file system；由 `scripts/port.sh build` 呼叫 |
| `scripts/build.sh [--force] DIR [NAME...]`、`scripts/check.sh`、`scripts/clean.sh`、`scripts/set-version.sh VERSION` | WireOS 用來建置、檢查、清理每個 repository，並賦予它系統版本的四個 script。對這個 repository，WireOS 還會呼叫 `scripts/build.sh --list DIR`，並在移除自己的 `out/` 之前呼叫 `scripts/port.sh unsaved` |
| `tests/` | `scripts/port.sh` 的測試，由 `scripts/check.sh` 執行。測試以當場建立的 git repository 作為 upstream，不使用網路。image 測試會用 podman 建置 image 並使用網路，只有 `scripts/check.sh --images` 才會執行；`tests/st/` 是這些測試用來測試兩個終端機的 display，以 Python 撰寫，`tests/ghostty/` 是 ghostty 的測試 |
| `docs/images.md` | container image：目錄結構、共用的部分，以及 WireOS 的 launcher service 如何使用 image |
| `VERSION` | 系統的版本，WireOS 的每個 repository 都帶有。它不是任何 port 的版本 |

upstream 的原始碼不會 commit 到這裡。它會被抓取到**工作目錄**，在那裡套用
patch 並建置：

| 路徑 | 內容 |
|---|---|
| `$PORTS_WORK_DIR/NAME/source/` | upstream 的原始碼，是一個 git repository，port 的 patch 和檔案是 branch `port` 上的 commit |
| `$PORTS_WORK_DIR/NAME/build/` | port 的 recipe 在兩次建置之間保留的東西 |
| `$PORTS_WORK_DIR/NAME/install/` | 有 image 的 port，其 recipe 安裝的東西，之後會加進 runtime image |

有設定 `PORTS_WORK_DIR` 時，工作目錄就是它。沒有設定、而這個 repository 是
checkout 在 WireOS 的 tree 中（位於某個含有 `world.lock` 和
`scripts/make-world.sh` 的目錄的 `world/linux-ports`）時，工作目錄是那個
tree 的 `out/linux-ports`，WireOS 自己設定的也是它：手動執行
`scripts/port.sh fetch st` 和 WireOS 的建置用的是同一個
`out/linux-ports/st`，checkout 裡不會產生任何東西。其他情況下，它是這個
repository 中的 `work/`，git 會忽略該目錄。`scripts/port.sh status` 會先印出
這個目錄。`PORTS_DIR` 可指定這裡的 `ports/` 以外的 ports 目錄，它的 `base/`
和 `lib/` 在它旁邊，測試就是這樣用的。

這些 script 需要 bash、git，以及 GNU coreutils、findutils、sed 和 tar，
Debian 系統都有。有 `Containerfile` 的 port 還需要
[podman](https://podman.io)，用來建置它的 image 並在 image 中編譯；主機上
不需要編譯器，也不需要標頭檔。st 的 image 測試還需要
[uv](https://docs.astral.sh/uv/)，用來執行測試的 Python。

### port.toml

```toml
name = "st"
upstream = "https://git.suckless.org/st"
commit = "fdaadd5b1e1bc900769b3c38031c0a658e5cd4da"
sha256 = "9cf218deffe0e8ee9027c7b1a9a6d91f6d8ee6fe24171733590e98909dcf007f"
license = "MIT"
summary = "A terminal emulator that uses no toolkit, with a ViewWire front end in place of its X11 one"
program = "/usr/bin/st"
```

這個檔案是由 shell script 讀取，而不是 TOML parser，所以只使用兩者讀法
相同的 TOML 子集：註解、空行，以及 `key = "value"` 形式的行，空白必須完全
如此，value 中不可有跳脫字元。前六個 key 都必須出現，且各只出現一次，
除了 `program` 以外的其他 key 一律視為錯誤；日後新增的欄位會連同 script
一起加入。

- `name` 是目錄的名稱：小寫字母、數字，以及 `+`、`.`、`_`、`-`，以字母或
  數字開頭。
- `upstream` 是一個 git repository：`https://`、`git://`、`ssh://` 或
  `file://` URL，或是絕對路徑。
- `commit` 是 commit 的完整 hash，絕不是 branch 或 tag，因為那些可以被
  移動。
- `sha256` 是該 commit 的原始碼的 SHA-256，定義見下文。
- `license` 是 upstream 授權的 SPDX expression，patch 也適用同一授權。
- `program` 是 WireOS 要啟動的程式在 runtime image 中的路徑：絕對路徑，由
  字母、數字，以及 `+`、`.`、`_`、`-` 組成。有 `Containerfile` 的 port 必須
  指定它，其他 port 不可指定。

### 原始碼的 SHA-256

`sha256` 是一份 manifest 的 SHA-256。manifest 中，commit 的 tree 裡每個
檔案有一筆記錄，順序與 `git ls-tree -r` 相同，也就是路徑的位元組順序：

```
MODE SP HASH SP PATH NUL
```

`MODE` 是 git 記錄的檔案 mode：`100644`、`100755`，symbolic link 是
`120000`，submodule 是 `160000`。`HASH` 是檔案內容的 SHA-256，以小寫十六
進位表示；symbolic link 則是其目標的 SHA-256；submodule 則是 git 記錄的
commit，原樣寫入。`PATH` 是從 tree 根目錄算起的路徑，以位元組表示，不加
引號。`SP` 是一個空白，`NUL` 是一個零位元組。`scripts/port.sh sha256 NAME`
會印出這個值。

之所以這樣定義，而不是取 `git archive` 輸出的 SHA-256，是因為它只取決於
內容。tar 封存檔的位元組並不保證在不同版本的 git 之間相同，而且
`.gitattributes` 中的 `export-subst` 和 `export-ignore` 會改變封存的內容。
git 自己的 tree hash 是穩定的，但用的是 SHA-1：以 `git ls-tree` 的 blob
hash 組成的 manifest，並不會比 commit hash 多保證什麼。代價是抓取 commit
時要對每個檔案的內容計算 hash。

這個 hash 涵蓋 commit 的 tree，不涵蓋它的歷史或 commit message。檔案
相同的兩個 commit，`sha256` 也相同。

## 在 port 上工作

```sh
scripts/port.sh fetch st     # port.toml 指定的 commit，抓到 source/ 並驗證
scripts/port.sh patch st     # branch "port"：先 patches/，再 files/
```

只有兩個步驟使用網路：抓取原始碼，也就是這裡的 `fetch`，以及下文的
`rebase` 和 `new`，它們也會抓取 commit；以及建置 image，也就是 `image`，
它會下載 Debian 的套件；若某個 port 需要 Debian 沒有的東西，
也會下載它：每次下載是一個檔案，以 `Containerfile` 中的 SHA-256 固定，
並在解開之前驗證：ghostty 就是這樣下載 Zig、libghostty-vt 的 Zig 套件
和 Ghostty 的主題。伺服器允許以 hash 取得 commit 時，`fetch` 只抓取
那一個 commit，否則抓取所有 branch 和 tag；它會驗證拿到的確實是那個
commit，而且 SHA-256 與 `port.toml` 中的相同，只要有一項不成立，就不會留下
`source/`。

接著在 `$PORTS_WORK_DIR/st/source` 中編輯，並用 git 在 branch `port` 上
commit：每個應該成為一個 patch 的修改各一個 commit。然後：

```sh
scripts/port.sh save st      # 把 commit 寫回 patches/ 和 files/
git add st && git commit     # 在這裡：要保存的是 port
```

`save` 依路徑劃分這些 commit。upstream 在該 commit 沒有的路徑，就是
`files/` 中的檔案，內容取自 branch 的頂端，不論是哪些 commit 造成的。這些
commit 對 upstream 既有路徑的修改則是 patch：每個有這類修改的 commit 各
一個，依序排列。因此要新增檔案，只要在 `source/` 中建立並 commit 即可；
`patch` 為 `files/` 建立的那個 commit 之後落在 branch 的中間也沒有關係。
upstream 既有的檔案若被重新命名，會變成 patch 中的刪除，加上 `files/` 中的
一個檔案。`files/` 只能放一般檔案，merge commit 無法 save。

先 `patch` 再 `save`，會得到逐位元組相同的 `patches/` 和 `files/`：patch
中沒有 commit hash、沒有 git 的版本，blob hash 是完整的，而且執行 `git` 時
不使用使用者的設定。`save` 在取代任何東西之前，會把寫出的內容套用到
upstream commit 上，並驗證結果就是 branch 的 tree。

```sh
scripts/port.sh status       # 每個 port：fetch 了嗎？套用了嗎？有未儲存的工作嗎？
scripts/port.sh unsaved      # 如果有，就失敗並列出那些 port
```

**未儲存**（unsaved）的工作，是指在 `source/` 中、但既不在 port 也不在
upstream 中的東西：尚未 commit 的修改、git 既未追蹤也未忽略的檔案、上次
`patch` 或 `save` 之後任何 branch 上的 commit、停在中途的 `git am` 或
`git rebase`。沒有 `--force` 時，`patch` 和 `distclean` 會拒絕丟棄未儲存的
工作，`save` 也會拒絕取代一個在套用之後被改過的 port。在 WireOS 中，工作
目錄位於 `out/` 之下，而 `out/` 會被整個移除：WireOS 的
`scripts/make-clean.sh` 會先執行 `unsaved`，有未儲存的工作就停下來。

```sh
scripts/port.sh image st         # 用 podman 建置這個 port 的 image
scripts/port.sh build st DIR     # 以 source/ 目前的樣子執行 recipe，然後匯出
scripts/port.sh clean st         # 移除 build/ 和 install/
scripts/port.sh distclean st     # 移除這個 port 的工作目錄
```

### 升級到新的 upstream commit

```sh
scripts/port.sh rebase st COMMIT
```

它會抓取該 commit，把 branch `port` rebase 到它上面，並重新寫出
`port.toml` 中的 `commit` 和 `sha256`、`patches/` 以及 `files/`。如果某個
patch 發生衝突，rebase 會停在 `source/` 中：在那裡用 git 解決衝突、
`git add`、`git rebase --continue`，再執行一次相同的命令來完成；或者
`git rebase --abort`，一切維持原狀。

### 新增 port

```sh
scripts/port.sh new NAME UPSTREAM COMMIT
```

它會抓取該 commit，並寫出含 SHA-256 的 `ports/NAME/port.toml` 和
`ports/NAME/README.md`。設定 `license` 和 `summary`，然後 `patch`，再照上面的
方式工作。

### Build recipe

`scripts/port.sh build NAME DIR` 會在 port 的 `build/` 目錄中執行
`ports/NAME/scripts/build.sh SOURCE OUT`。`SOURCE` 是套用 patch 後的原始碼，
`OUT` 是安裝的位置，兩者都是絕對路徑。`PORT_BUILD_DIR` 是 build 目錄，
`PORT_DIR` 是 port 的目錄，`PORT_NAME` 是它的名稱。recipe 不使用網路，而且
只寫入 build 目錄和 `OUT`：建置之後如果 git 發現原始碼有變動，建置就算
失敗。

recipe 還可以讀取另外兩個目錄，各自在存在時才提供。`PORTS_LIB_DIR` 是這個
repository 的 `lib/`，也就是 port 共用的東西：
[`lib/viewwire-c`](../../../lib/viewwire-c/README.md) 是給以 C 撰寫的 port
使用的 ViewWire protocol，[`lib/wireos-c`](../../../lib/wireos-c/README.md)
是給它使用的 WireOS system channel。`VIEWWIRE_PROTO_DIR` 是某個 ViewWire checkout 的
`proto/`，裡面有 protocol 的 `.proto` 檔：這個 checkout 由 `VIEWWIRE_DIR`
指定，WireOS 會為它建置的每個 repository 設定這個變數；沒有設定時，則是這個
repository 旁邊的 `viewwire/`，也就是 WireOS 放置它的位置。port 在建置時由
這個檔案產生 protocol 的程式碼，所以它使用的 protocol 就是與它一起建置的
系統的 protocol。

有 `Containerfile` 的 port 是在它的 build image 中編譯的，podman 以
`--network=none` 啟動這個 container：recipe 沒有網路，除了原始碼、port
和上述兩個目錄（全部為唯讀）以外看不到主機上的任何東西，只能寫入 build
目錄和 `OUT`。
`OUT` 是 runtime image 的根目錄，所以程式放在 `OUT/usr/bin`。
`SOURCE_DATE_EPOCH` 是 base 的 snapshot 的時間。主機上不需要編譯器。接著
`build` 會把 runtime image 連同 recipe 安裝的東西一起匯出，說明見下文。

沒有 `Containerfile` 的 port 是在主機上以主機的編譯器建置的，程式放在
`OUT/bin`。這裡沒有任何 port 是這樣建置的。既沒有 recipe 也沒有
`Containerfile` 的 port 什麼都不建置。

`scripts/build.sh DIR` 會把每個 port 建置到 `DIR` 中，需要時先 fetch、
patch 並建置它們的 image，所以第一次執行會使用網路。
`scripts/build.sh DIR NAME...` 只建置指名的 port：WireOS 的
`scripts/make-world.sh` 指名 registry 中有的 port，`scripts/make-ports.sh`
指名交給它的 port。

### 什麼算是 up to date

`scripts/port.sh all NAME DIR`（`scripts/build.sh` 也一樣）在 port 的 image
是由相同的 **input** 建置出來時，會保留它不動，並說明這一點。port 的 input
是：

| Input | 內容 |
|---|---|
| port 本身 | `ports/NAME/`：`port.toml`、`patches/`、`files/`、`Containerfile`、`scripts/` 和 `settings.json` |
| base | `base/` |
| port 共用的東西 | `lib/` |
| protocol | ViewWire 的 `proto/`，也就是交給 recipe 的那一份 |
| script | 這裡的 `scripts/`，負責建置和匯出 |
| 原始碼 | 只有在 `source/` 有未儲存的工作時：它當下的 tree，包含尚未 commit 的檔案 |

每個檔案計入的是路徑、權限和 SHA-256；時間不計入，`README.md` 也不計入。
全部內容的 SHA-256 就是 image 的 `manifest.toml` 中的 `inputs_sha256`。計算
它不需要 image、不需要網路，甚至不需要原始碼，所以 up to date 的 port 只花
不到一秒，已有匯出 image 的機器不需要 podman 就能知道這一點。

`all` 和 `build.sh` 的 `--force` 會建置 up to date 的 port。它使用 podman
的 cache，也不會丟棄任何工作：那是 `image --force` 和 `patch --force` 做的
事，不會連帶發生。`scripts/port.sh built DIR` 和
`scripts/build.sh --list DIR` 會說明每個 port 在 `DIR` 中的 image 是尚未
建置、out of date，還是 up to date。

不算 input 的東西：podman 的 image，它們以 recipe 命名，缺少時才建置；以及
podman 和主機上各種工具的版本。

### Container image

每個 port 都在自己的 container image 中建置和執行，image 中有它相依的
函式庫。這是 WireOS 唯一執行非自行從原始碼建置的 binary 的地方
（[原則 3](https://github.com/wireos-dev/wireos/blob/main/docs/philosophy.md)）：
image 的 base 是 Debian 的 binary 套件。細節、量測結果，以及 launcher
service 如何使用 image，見 [docs/images.md](../../images.md)；簡述如下：

- **一個固定版本的 base。** `base/base.toml` 以 digest 指定 Debian 的
  image，並指定讀取 `snapshot.debian.org` 的時間，所以同一份 recipe 日後
  安裝的仍是相同套件的相同版本。每個 port 的 `Containerfile` 有 `build` 和
  `runtime` 兩個 stage，都是 `FROM ${BASE}`：base 的 layer 在 podman 的
  儲存空間中只存在一份。
- **podman 只是建置工具。** `scripts/port.sh image NAME` 建置這三個
  image。系統執行時，沒有任何東西在 container 中執行。
- **image 會匯出成一個目錄。** `build` 會寫出 `DIR/images/linux-ports/NAME/`：
  `rootfs/` 是唯讀的 root file system，launcher service 把它作為 app 的
  sandbox 的 `/`；`manifest.toml` 記錄程式、執行時使用的 UID 和 GID、
  image、base 以及 snapshot；`packages` 列出其中每個 Debian 套件及其版本；
  `files` 列出每個檔案及其 SHA-256；`setuid` 列出被移除 setuid 或 setgid
  位元的檔案；port 有 `settings.json` 時，也會有它。base 只匯出一次，放在 `DIR/images/linux-ports/base/`；port 的 image 中
  與 base 相同的檔案，是指向 base 的 hard link：不論有多少 port，在磁碟上
  和 page cache 中都只有一份。
- **有 image 的 port 不會在 `DIR/bin` 中放任何東西**：WireOS 會以主機
  自己的檔案系統啟動那裡的程式。
- **相同的 recipe 得到相同的 tree。** 匯出的檔案不帶有建置的時間、擁有者或
  umask，而且都不可寫入。

```sh
scripts/port.sh all st out                   # fetch、patch、image、build、匯出
tests/run-image.sh out/images/linux-ports/st -v   # 以 launcher service 採用的方式啟動
```

### 信任範圍

port 是受信任的：它的 recipe 會被執行，port 有 image 時是在沒有網路的
container 中執行。抓取來的原始碼則不受信任，套件的內容也一樣：兩者都不會
直接在主機上執行，只會在 podman 的 container 中執行（image 安裝套件時有
網路，編譯原始碼時絕對沒有），以及為了啟動程式，在 bubblewrap 的 sandbox
中執行。
`fetch`、`patch`、`save`、`status`、`unsaved` 和 `rebase` 不會執行其中的
任何東西：git 執行時不使用 hook，除了 fetch 以外不使用使用者和系統的
設定，也不使用會執行命令的 transport。`files/` 中的檔案不能是 symbolic
link、不能位於 `.git` 之內、不能取代原始碼中的檔案，也不能經由原始碼中的
symbolic link 寫入；`git am` 會拒絕要寫到 work tree 之外的 patch。

## 授權

這裡的 recipe 和新寫的檔案採用 MIT 授權，見 [LICENSE](../../../LICENSE)。
patch 是它所修改的軟體的衍生著作，適用該軟體的授權，授權名稱記在
`port.toml` 中。
