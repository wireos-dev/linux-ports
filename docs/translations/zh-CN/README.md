# Linux ports

[English](../../../README.md) · [繁體中文](../zh-TW/README.md)

> 本文件译自英文版 [README.md](../../../README.md)，内容以英文版为准。

把现有的 Linux 软件移植到 [WireOS](https://github.com/wireos-dev/wireos)
的 ports，仿照 FreeBSD 的 ports。一个 port 不包含软件本身：它指明要获取的
upstream 仓库和 commit，并存放 patch 以及新增的文件，让该软件成为
[ViewWire](https://github.com/wireos-dev/viewwire) app，也就是向 display
发送 scene graph 而不是像素的 app。

## Ports

| Port | Upstream | 状态 |
|---|---|---|
| [ghostty](../../../ports/ghostty/README.md) | [Ghostty](https://ghostty.org) 的终端核心 libghostty-vt | 已是 ViewWire app：libghostty-vt 加上这个 port 自己用 layer 组成的 front end，取代 Ghostty 的 GTK app 和 OpenGL renderer，并在 app 的 sandbox 中运行 shell。尚无选择、剪贴板、指针和向上滚动。WireOS 把它作为 Terminal 启动 |
| [st](../../../ports/st/README.md) | [st](https://st.suckless.org)，一个不使用 toolkit 的终端模拟器 | 已是 ViewWire app：用 layer 组成的 front end 取代 X11 的 front end，并在 app 的 sandbox 中运行 shell。尚无选择、剪贴板和指针。保留作为参考用的 port |

之后是 GTK 4。

## 目录结构

port 在这里的名称就是单纯的 `st`，`scripts/port.sh` 用的就是它。从仓库之外，
要连同仓库一起指名：`linux-ports/st`。WireOS 在 registry 和
`scripts/make-ports.sh linux-ports/st` 中都这样称呼它，为它生成的东西也放在
这个名称之下，所以另一个 ports 仓库可以有自己的 `st`。

每个 port 是 `ports/` 下一个以软件命名的目录。port 独占这个目录，与共用的
部分分开，即使有上百个 port 也不会塞满仓库的最上层；这也为日后像 FreeBSD
ports 那样的分类（`x11/st`）留出空间，目前还没有使用分类。

| 路径 | 内容 |
|---|---|
| `ports/NAME/port.toml` | upstream 仓库、commit、源代码的 SHA-256、许可证，以及摘要 |
| `ports/NAME/patches/` | 对 upstream 已有文件的修改，是 `git format-patch` 生成的 patch series |
| `ports/NAME/files/` | upstream 没有的文件，整个新增到源代码中 |
| `ports/NAME/Containerfile` | 这个 port 用来构建和运行的 container image，可省略：`build` 和 `runtime` 两个 stage，都以 base image 为基础 |
| `ports/NAME/scripts/build.sh` | 这个 port 的 build recipe，可省略 |
| `ports/NAME/README.md` | 这个 port 改了什么，以及原因 |
| `ports/NAME/settings.json` | port 的设置的声明，可省略：WireOS 的 Settings app 显示什么，以及 launcher service 如何把设置写进 port 自己的设置文件。它会被复制到导出的 image 的 `manifest.toml` 旁边，由 WireOS 检查（[WireOS 的 design decision 31](https://github.com/wireos-dev/wireos/blob/main/docs/design-decisions.md)） |
| `ports/NAME/decisions.md` | 只关于这个 port 的决定，连同考虑过的其他做法和理由；有决定时才有 |

其余是机制本身：

| 路径 | 内容 |
|---|---|
| `scripts/port.sh` | 处理单个 port：`fetch`、`patch`、`save`、`status`、`image`、`build`、`rebase`、`new`，以及下文提到的其他子命令。每个子命令是 `scripts/lib/` 中的一个文件 |
| `lib/` | port 共用的东西。`lib/viewwire-c` 是给用 C 编写的 port 使用的 ViewWire protocol：message 是在构建 port 时由 ViewWire 的 `.proto` 文件生成的。`lib/wireos-c` 是给 C port 使用的 WireOS system channel，用于 app 的菜单和设置 |
| `base/` | 每个 port 的 image 共用的 base image：`base.toml` 用 image 的 digest 和 snapshot 的时间固定 Debian 的版本，`Containerfile` 用来构建它 |
| `scripts/rootfs.sh` | 把 image 的归档文件做成目录中的 root file system；由 `scripts/port.sh build` 调用 |
| `scripts/build.sh [--force] DIR [NAME...]`、`scripts/check.sh`、`scripts/clean.sh`、`scripts/set-version.sh VERSION` | WireOS 用来构建、检查、清理每个仓库，并赋予它系统版本的四个脚本。对这个仓库，WireOS 还会调用 `scripts/build.sh --list DIR`，并在删除自己的 `out/` 之前调用 `scripts/port.sh unsaved` |
| `tests/` | `scripts/port.sh` 的测试，由 `scripts/check.sh` 运行。测试以当场创建的 git 仓库作为 upstream，不使用网络。image 测试会用 podman 构建 image 并使用网络，只有 `scripts/check.sh --images` 才会运行；`tests/st/` 是这些测试用来测试两个终端的 display，用 Python 编写，`tests/ghostty/` 是 ghostty 的测试 |
| `docs/images.md` | container image：目录结构、共享的部分，以及 WireOS 的 launcher service 如何使用 image |
| `VERSION` | 系统的版本，WireOS 的每个仓库都带有。它不是任何 port 的版本 |

upstream 的源代码不会 commit 到这里。它会被获取到**工作目录**，在那里应用
patch 并构建：

| 路径 | 内容 |
|---|---|
| `$PORTS_WORK_DIR/NAME/source/` | upstream 的源代码，是一个 git 仓库，port 的 patch 和文件是 branch `port` 上的 commit |
| `$PORTS_WORK_DIR/NAME/build/` | port 的 recipe 在两次构建之间保留的东西 |
| `$PORTS_WORK_DIR/NAME/install/` | 有 image 的 port，其 recipe 安装的东西，之后会加入 runtime image |

设置了 `PORTS_WORK_DIR` 时，工作目录就是它。没有设置、而这个仓库是 checkout
在 WireOS 的 tree 中（位于某个含有 `world.lock` 和 `scripts/make-world.sh`
的目录的 `world/linux-ports`）时，工作目录是那个 tree 的 `out/linux-ports`，
WireOS 自己设置的也是它：手动运行 `scripts/port.sh fetch st` 和 WireOS 的
构建用的是同一个 `out/linux-ports/st`，checkout 里不会生成任何东西。其他
情况下，它是这个仓库中的 `work/`，git 会忽略该目录。`scripts/port.sh status`
会先打印这个目录。`PORTS_DIR` 可以指定这里的 `ports/` 以外的 ports 目录，
它的 `base/` 和 `lib/` 在它旁边，测试就是这样用的。

这些脚本需要 bash、git，以及 GNU coreutils、findutils、sed 和 tar，
Debian 系统都有。有 `Containerfile` 的 port 还需要
[podman](https://podman.io)，用来构建它的 image 并在 image 中编译；主机上
不需要编译器，也不需要头文件。st 的 image 测试还需要
[uv](https://docs.astral.sh/uv/)，用来运行测试的 Python。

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

这个文件由 shell 脚本读取，而不是 TOML parser，所以只使用两者读法相同的
TOML 子集：注释、空行，以及 `key = "value"` 形式的行，空格必须完全如此，
value 中不能有转义字符。前六个 key 都必须出现，且各只出现一次，除了
`program` 以外的其他 key 一律视为错误；以后新增的字段会连同脚本一起
加入。

- `name` 是目录的名称：小写字母、数字，以及 `+`、`.`、`_`、`-`，以字母或
  数字开头。
- `upstream` 是一个 git 仓库：`https://`、`git://`、`ssh://` 或 `file://`
  URL，或者绝对路径。
- `commit` 是 commit 的完整 hash，绝不是 branch 或 tag，因为那些可以被
  移动。
- `sha256` 是该 commit 的源代码的 SHA-256，定义见下文。
- `license` 是 upstream 许可证的 SPDX expression，patch 也适用同一许可证。
- `program` 是 WireOS 要启动的程序在 runtime image 中的路径：绝对路径，由
  字母、数字，以及 `+`、`.`、`_`、`-` 组成。有 `Containerfile` 的 port 必须
  指定它，其他 port 不能指定。

### 源代码的 SHA-256

`sha256` 是一份 manifest 的 SHA-256。manifest 中，commit 的 tree 里每个
文件有一条记录，顺序与 `git ls-tree -r` 相同，也就是路径的字节顺序：

```
MODE SP HASH SP PATH NUL
```

`MODE` 是 git 记录的文件 mode：`100644`、`100755`，symbolic link 是
`120000`，submodule 是 `160000`。`HASH` 是文件内容的 SHA-256，以小写十六
进制表示；symbolic link 则是其目标的 SHA-256；submodule 则是 git 记录的
commit，原样写入。`PATH` 是从 tree 根目录算起的路径，以字节表示，不加
引号。`SP` 是一个空格，`NUL` 是一个零字节。`scripts/port.sh sha256 NAME`
会打印这个值。

之所以这样定义，而不是取 `git archive` 输出的 SHA-256，是因为它只取决于
内容。tar 归档的字节并不保证在不同版本的 git 之间相同，而且
`.gitattributes` 中的 `export-subst` 和 `export-ignore` 会改变归档的内容。
git 自己的 tree hash 是稳定的，但用的是 SHA-1：由 `git ls-tree` 的 blob
hash 组成的 manifest，并不会比 commit hash 多保证什么。代价是获取 commit
时要对每个文件的内容计算 hash。

这个 hash 覆盖 commit 的 tree，不覆盖它的历史或 commit message。文件
相同的两个 commit，`sha256` 也相同。

## 在 port 上工作

```sh
scripts/port.sh fetch st     # port.toml 指定的 commit，获取到 source/ 并验证
scripts/port.sh patch st     # branch "port"：先 patches/，再 files/
```

只有两个步骤使用网络：获取源代码，也就是这里的 `fetch`，以及下文的
`rebase` 和 `new`，它们也会获取 commit；以及构建 image，也就是 `image`，
它会下载 Debian 的软件包；如果某个 port 需要 Debian 没有的东西，
也会下载它：每次下载是一个文件，用 `Containerfile` 中的 SHA-256 固定，
并在解包之前验证：ghostty 就是这样下载 Zig、libghostty-vt 的 Zig 软件包
和 Ghostty 的主题。服务器允许按 hash 获取 commit 时，`fetch` 只获取
那一个 commit，否则获取所有 branch 和 tag；它会验证拿到的确实是那个
commit，而且 SHA-256 与 `port.toml` 中的相同，只要有一项不成立，就不会留下
`source/`。

接着在 `$PORTS_WORK_DIR/st/source` 中编辑，并用 git 在 branch `port` 上
commit：每个应该成为一个 patch 的修改各一个 commit。然后：

```sh
scripts/port.sh save st      # 把 commit 写回 patches/ 和 files/
git add st && git commit     # 在这里：要保存的是 port
```

`save` 按路径划分这些 commit。upstream 在该 commit 没有的路径，就是
`files/` 中的文件，内容取自 branch 的顶端，不论是哪些 commit 造成的。这些
commit 对 upstream 已有路径的修改则是 patch：每个有这类修改的 commit 各
一个，按顺序排列。因此要新增文件，只要在 `source/` 中创建并 commit 即可；
`patch` 为 `files/` 创建的那个 commit 之后落在 branch 的中间也没有关系。
upstream 已有的文件如果被重命名，会变成 patch 中的删除，加上 `files/` 中的
一个文件。`files/` 只能放普通文件，merge commit 无法 save。

先 `patch` 再 `save`，会得到逐字节相同的 `patches/` 和 `files/`：patch
中没有 commit hash、没有 git 的版本，blob hash 是完整的，而且运行 `git` 时
不使用用户的配置。`save` 在替换任何东西之前，会把写出的内容应用到
upstream commit 上，并验证结果就是 branch 的 tree。

```sh
scripts/port.sh status       # 每个 port：fetch 了吗？应用了吗？有未保存的工作吗？
scripts/port.sh unsaved      # 如果有，就失败并列出那些 port
```

**未保存**（unsaved）的工作，是指在 `source/` 中、但既不在 port 也不在
upstream 中的东西：尚未 commit 的修改、git 既未跟踪也未忽略的文件、上次
`patch` 或 `save` 之后任何 branch 上的 commit、停在中途的 `git am` 或
`git rebase`。没有 `--force` 时，`patch` 和 `distclean` 会拒绝丢弃未保存的
工作，`save` 也会拒绝替换一个在应用之后被改过的 port。在 WireOS 中，工作
目录位于 `out/` 之下，而 `out/` 会被整个删除：WireOS 的
`scripts/make-clean.sh` 会先运行 `unsaved`，有未保存的工作就停下来。

```sh
scripts/port.sh image st         # 用 podman 构建这个 port 的 image
scripts/port.sh build st DIR     # 以 source/ 当前的样子运行 recipe，然后导出
scripts/port.sh clean st         # 删除 build/ 和 install/
scripts/port.sh distclean st     # 删除这个 port 的工作目录
```

### 升级到新的 upstream commit

```sh
scripts/port.sh rebase st COMMIT
```

它会获取该 commit，把 branch `port` rebase 到它上面，并重新写出
`port.toml` 中的 `commit` 和 `sha256`、`patches/` 以及 `files/`。如果某个
patch 发生冲突，rebase 会停在 `source/` 中：在那里用 git 解决冲突、
`git add`、`git rebase --continue`，再运行一次相同的命令来完成；或者
`git rebase --abort`，一切保持原样。

### 新增 port

```sh
scripts/port.sh new NAME UPSTREAM COMMIT
```

它会获取该 commit，并写出含 SHA-256 的 `ports/NAME/port.toml` 和
`ports/NAME/README.md`。设置 `license` 和 `summary`，然后 `patch`，再按上面的
方式工作。

### Build recipe

`scripts/port.sh build NAME DIR` 会在 port 的 `build/` 目录中运行
`ports/NAME/scripts/build.sh SOURCE OUT`。`SOURCE` 是应用 patch 后的源代码，
`OUT` 是安装的位置，两者都是绝对路径。`PORT_BUILD_DIR` 是 build 目录，
`PORT_DIR` 是 port 的目录，`PORT_NAME` 是它的名称。recipe 不使用网络，而且
只写入 build 目录和 `OUT`：构建之后如果 git 发现源代码有变动，构建就算
失败。

recipe 还可以读取另外两个目录，各自在存在时才提供。`PORTS_LIB_DIR` 是这个
仓库的 `lib/`，也就是 port 共用的东西：
[`lib/viewwire-c`](../../../lib/viewwire-c/README.md) 是给用 C 编写的 port
使用的 ViewWire protocol，[`lib/wireos-c`](../../../lib/wireos-c/README.md)
是给它使用的 WireOS system channel。`VIEWWIRE_PROTO_DIR` 是某个 ViewWire checkout 的
`proto/`，里面有 protocol 的 `.proto` 文件：这个 checkout 由 `VIEWWIRE_DIR`
指定，WireOS 会为它构建的每个仓库设置这个变量；没有设置时，则是这个
仓库旁边的 `viewwire/`，也就是 WireOS 放置它的位置。port 在构建时由
这个文件生成 protocol 的代码，所以它使用的 protocol 就是与它一起构建的
系统的 protocol。

有 `Containerfile` 的 port 是在它的 build image 中编译的，podman 以
`--network=none` 启动这个 container：recipe 没有网络，除了源代码、port
和上述两个目录（全部为只读）以外看不到主机上的任何东西，只能写入 build
目录和 `OUT`。
`OUT` 是 runtime image 的根目录，所以程序放在 `OUT/usr/bin`。
`SOURCE_DATE_EPOCH` 是 base 的 snapshot 的时间。主机上不需要编译器。接着
`build` 会把 runtime image 连同 recipe 安装的东西一起导出，说明见下文。

没有 `Containerfile` 的 port 是在主机上用主机的编译器构建的，程序放在
`OUT/bin`。这里没有任何 port 是这样构建的。既没有 recipe 也没有
`Containerfile` 的 port 什么都不构建。

`scripts/build.sh DIR` 会把每个 port 构建到 `DIR` 中，需要时先 fetch、
patch 并构建它们的 image，所以第一次运行会使用网络。
`scripts/build.sh DIR NAME...` 只构建指名的 port：WireOS 的
`scripts/make-world.sh` 指名 registry 中有的 port，`scripts/make-ports.sh`
指名交给它的 port。

### 什么算是 up to date

`scripts/port.sh all NAME DIR`（`scripts/build.sh` 也一样）在 port 的 image
是由相同的 **input** 构建出来时，会保留它不动，并说明这一点。port 的 input
是：

| Input | 内容 |
|---|---|
| port 本身 | `ports/NAME/`：`port.toml`、`patches/`、`files/`、`Containerfile`、`scripts/` 和 `settings.json` |
| base | `base/` |
| port 共用的东西 | `lib/` |
| protocol | ViewWire 的 `proto/`，也就是交给 recipe 的那一份 |
| 脚本 | 这里的 `scripts/`，负责构建和导出 |
| 源代码 | 只有在 `source/` 有未保存的工作时：它当前的 tree，包含尚未 commit 的文件 |

每个文件计入的是路径、权限和 SHA-256；时间不计入，`README.md` 也不计入。
全部内容的 SHA-256 就是 image 的 `manifest.toml` 中的 `inputs_sha256`。计算
它不需要 image、不需要网络，甚至不需要源代码，所以 up to date 的 port 只花
不到一秒，已有导出 image 的机器不需要 podman 就能知道这一点。

`all` 和 `build.sh` 的 `--force` 会构建 up to date 的 port。它使用 podman
的 cache，也不会丢弃任何工作：那是 `image --force` 和 `patch --force` 做的
事，不会连带发生。`scripts/port.sh built DIR` 和
`scripts/build.sh --list DIR` 会说明每个 port 在 `DIR` 中的 image 是尚未
构建、out of date，还是 up to date。

不算 input 的东西：podman 的 image，它们以 recipe 命名，缺少时才构建；以及
podman 和主机上各种工具的版本。

### Container image

每个 port 都在自己的 container image 中构建和运行，image 中有它依赖的库。
这是 WireOS 唯一运行非自行从源代码构建的 binary 的地方
（[原则 3](https://github.com/wireos-dev/wireos/blob/main/docs/philosophy.md)）：
image 的 base 是 Debian 的 binary 软件包。细节、测量结果，以及 launcher
service 如何使用 image，见 [docs/images.md](../../images.md)；简述如下：

- **一个固定版本的 base。** `base/base.toml` 用 digest 指定 Debian 的
  image，并指定读取 `snapshot.debian.org` 的时间，所以同一份 recipe 以后
  安装的仍是相同软件包的相同版本。每个 port 的 `Containerfile` 有 `build`
  和 `runtime` 两个 stage，都是 `FROM ${BASE}`：base 的 layer 在 podman 的
  存储中只存在一份。
- **podman 只是构建工具。** `scripts/port.sh image NAME` 构建这三个
  image。系统运行时，没有任何东西在 container 中运行。
- **image 会导出成一个目录。** `build` 会写出 `DIR/images/linux-ports/NAME/`：
  `rootfs/` 是只读的 root file system，launcher service 把它作为 app 的
  sandbox 的 `/`；`manifest.toml` 记录程序、运行时使用的 UID 和 GID、
  image、base 以及 snapshot；`packages` 列出其中每个 Debian 软件包及其
  版本；`files` 列出每个文件及其 SHA-256；`setuid` 列出被去掉 setuid 或
  setgid 位的文件；port 有 `settings.json` 时，也会有它。base 只导出一次，放在 `DIR/images/linux-ports/base/`；port 的 image
  中与 base 相同的文件，是指向 base 的 hard link：不论有多少 port，在磁盘上
  和 page cache 中都只有一份。
- **有 image 的 port 不会在 `DIR/bin` 中放任何东西**：WireOS 会用主机
  自己的文件系统启动那里的程序。
- **相同的 recipe 得到相同的 tree。** 导出的文件不带有构建的时间、所有者或
  umask，而且都不可写入。

```sh
scripts/port.sh all st out                   # fetch、patch、image、build、导出
tests/run-image.sh out/images/linux-ports/st -v   # 以 launcher service 采用的方式启动
```

### 信任范围

port 是受信任的：它的 recipe 会被运行，port 有 image 时是在没有网络的
container 中运行。获取来的源代码则不受信任，软件包的内容也一样：两者都不会
直接在主机上运行，只会在 podman 的 container 中运行（image 安装软件包时有
网络，编译源代码时绝对没有），以及为了启动程序，在 bubblewrap 的 sandbox
中运行。
`fetch`、`patch`、`save`、`status`、`unsaved` 和 `rebase` 不会运行其中的
任何东西：git 运行时不使用 hook，除了 fetch 以外不使用用户和系统的配置，
也不使用会运行命令的 transport。`files/` 中的文件不能是 symbolic link、
不能位于 `.git` 之内、不能替换源代码中的文件，也不能经由源代码中的
symbolic link 写入；`git am` 会拒绝要写到 work tree 之外的 patch。

## 许可证

这里的 recipe 和新写的文件采用 MIT 许可证，见 [LICENSE](../../../LICENSE)。
patch 是它所修改的软件的衍生作品，适用该软件的许可证，许可证名称记在
`port.toml` 中。
