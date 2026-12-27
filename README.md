# Linux ports

[繁體中文](docs/translations/zh-TW/README.md) · [简体中文](docs/translations/zh-CN/README.md)

Ports of existing Linux software to
[WireOS](https://github.com/wireos-dev/wireos), after the ports of
FreeBSD. A port does not hold the software. It names the upstream
repository and the commit to fetch, and holds the patches and the files
that make the software a [ViewWire](https://github.com/wireos-dev/viewwire)
app: one that sends a scene graph to the display, not pixels.

There are no ports yet. The first one planned is
[st](https://st.suckless.org), a terminal emulator that uses no toolkit;
GTK 4 and then [Ghostty](https://ghostty.org) are to follow.

## Layout

Each port is a directory named for the software:

| Path | Contents |
|---|---|
| `NAME/port.toml` | The upstream repository, the commit, the SHA-256 of its source, the license, and the dependencies |
| `NAME/patches/` | The changes to the upstream source, as a patch series made by `git format-patch` |
| `NAME/files/` | Files added to the source as a whole |
| `NAME/README.md` | What the port changes, and why |

The upstream source is never committed here. It is fetched into WireOS's
`out/` directory, where the patches are applied and the port is built.

## License

The recipes and the files written here are under the MIT license; see
[LICENSE](LICENSE). A patch is a derivative work of the software it
changes and is under that software's license, which `port.toml` names.
