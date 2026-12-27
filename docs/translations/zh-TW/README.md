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
| [st](../../../st/README.md) | [st](https://st.suckless.org)，一個不使用 toolkit 的終端機模擬器 | 佔位用的 port，用來驗證 fetch、patch、save、build 的整個流程。它還不是 ViewWire app |

之後是 GTK 4，再來是 [Ghostty](https://ghostty.org)。

## 目錄結構

每個 port 是一個以軟體命名的目錄：

| 路徑 | 內容 |
|---|---|
| `NAME/port.toml` | upstream repository、commit、原始碼的 SHA-256、授權，以及摘要 |
| `NAME/patches/` | 對 upstream 既有檔案的修改，是 `git format-patch` 產生的 patch series |
| `NAME/files/` | upstream 沒有的檔案，整個新增到原始碼中 |
| `NAME/scripts/build.sh` | 這個 port 的 build recipe，可省略 |
| `NAME/README.md` | 這個 port 改了什麼，以及原因 |

其餘是機制本身：

| 路徑 | 內容 |
|---|---|
| `scripts/port.sh` | 處理單一 port：`fetch`、`patch`、`save`、`status`、`build`、`rebase`、`new`，以及下文提到的其他子命令。每個子命令是 `scripts/lib/` 中的一個檔案 |
| `scripts/build.sh DIR`、`scripts/check.sh`、`scripts/clean.sh`、`scripts/set-version.sh VERSION` | WireOS 用來建置、檢查、清理每個 repository，並賦予它系統版本的四個 script。WireOS 不會呼叫這裡的其他東西 |
| `tests/` | `scripts/port.sh` 的測試，由 `scripts/check.sh` 執行。測試以當場建立的 git repository 作為 upstream，不使用網路 |
| `VERSION` | 系統的版本，WireOS 的每個 repository 都帶有。它不是任何 port 的版本 |

upstream 的原始碼不會 commit 到這裡。它會被抓取到**工作目錄**，在那裡套用
patch 並建置：

| 路徑 | 內容 |
|---|---|
| `$PORTS_WORK_DIR/NAME/source/` | upstream 的原始碼，是一個 git repository，port 的 patch 和檔案是 branch `port` 上的 commit |
| `$PORTS_WORK_DIR/NAME/build/` | port 的 recipe 在兩次建置之間保留的東西 |

沒有設定 `PORTS_WORK_DIR` 時，它是這個 repository 中的 `work/`，git 會忽略
該目錄。WireOS 把它設為自己的 `out/ports/linux`。`PORTS_DIR` 可指定這個
repository 以外的 ports 目錄，測試就是這樣用的。

這些 script 需要 bash、git，以及 GNU coreutils、findutils、sed 和 tar，
Debian 系統都有。

### port.toml

```toml
name = "st"
upstream = "https://git.suckless.org/st"
commit = "fdaadd5b1e1bc900769b3c38031c0a658e5cd4da"
sha256 = "9cf218deffe0e8ee9027c7b1a9a6d91f6d8ee6fe24171733590e98909dcf007f"
license = "MIT"
summary = "A terminal emulator that uses no toolkit; a placeholder port that proves the cycle"
```

這個檔案是由 shell script 讀取，而不是 TOML parser，所以只使用兩者讀法
相同的 TOML 子集：註解、空行，以及 `key = "value"` 形式的行，空白必須完全
如此，value 中不可有跳脫字元。六個 key 都必須出現，且各只出現一次，其他
key 一律視為錯誤；日後新增的欄位（例如相依套件或 container image）會連同
script 一起加入。

- `name` 是目錄的名稱：小寫字母、數字，以及 `+`、`.`、`_`、`-`，以字母或
  數字開頭。
- `upstream` 是一個 git repository：`https://`、`git://`、`ssh://` 或
  `file://` URL，或是絕對路徑。
- `commit` 是 commit 的完整 hash，絕不是 branch 或 tag，因為那些可以被
  移動。
- `sha256` 是該 commit 的原始碼的 SHA-256，定義見下文。
- `license` 是 upstream 授權的 SPDX expression，patch 也適用同一授權。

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

抓取是唯一使用網路的步驟：這裡的 `fetch`，以及下文的 `rebase` 和 `new`，
它們也會抓取 commit。伺服器允許以 hash 取得 commit 時，它只抓取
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
目錄位於 `out/` 之下，而 `out/` 會被整個移除，所以移除之前請先看
`unsaved`。

```sh
scripts/port.sh build st DIR     # 以 source/ 目前的樣子執行 recipe
scripts/port.sh clean st         # 移除 build/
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

它會抓取該 commit，並寫出含 SHA-256 的 `NAME/port.toml` 和
`NAME/README.md`。設定 `license` 和 `summary`，然後 `patch`，再照上面的
方式工作。

### Build recipe

`scripts/port.sh build NAME DIR` 會在 port 的 `build/` 目錄中執行
`NAME/scripts/build.sh SOURCE OUT`。`SOURCE` 是套用 patch 後的原始碼，
`OUT` 是 `DIR`，兩者都是絕對路徑：程式放在 `OUT/bin`。`PORT_BUILD_DIR` 是
build 目錄，`PORT_DIR` 是 port 的目錄，`PORT_NAME` 是它的名稱。recipe 不
使用網路，而且只寫入 build 目錄和 `OUT`：建置之後如果 git 發現原始碼有
變動，建置就算失敗。沒有 recipe 的 port 什麼都不建置。

`scripts/build.sh DIR` 會把每個 port 建置到 `DIR` 中，需要時先 fetch 和
patch，所以第一次執行會使用網路。

### 信任範圍

port 是受信任的：它的 recipe 會被執行。抓取來的原始碼則不受信任。
`fetch`、`patch`、`save`、`status`、`unsaved` 和 `rebase` 不會執行其中的
任何東西：git 執行時不使用 hook，除了 fetch 以外不使用使用者和系統的
設定，也不使用會執行命令的 transport。`files/` 中的檔案不能是 symbolic
link、不能位於 `.git` 之內、不能取代原始碼中的檔案，也不能經由原始碼中的
symbolic link 寫入；`git am` 會拒絕要寫到 work tree 之外的 patch。

## 授權

這裡的 recipe 和新寫的檔案採用 MIT 授權，見 [LICENSE](../../../LICENSE)。
patch 是它所修改的軟體的衍生著作，適用該軟體的授權，授權名稱記在
`port.toml` 中。
