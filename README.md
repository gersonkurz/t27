# T27

A fast, native Windows C++20 / WinUI 3 text editor focused on editing speed and effortless handling of multi-gigabyte files, built on **ScintillaWinUiPort** (a native WinUI 3 backend for Scintilla) and **Lexilla**.

## Goals

- **Speed first**: native C++20, Direct2D/DirectWrite viewport rendering via `SwapChainPanel`, zero Electron/WebView overhead.
- **Huge files**: 64-bit positions end-to-end, background loading via Scintilla's `ILoader`, and automatic large-file guardrails.
- **Clean upstream alignment**: `ScintillaWinUiPort` (`scintilla_winui/`) targets vanilla `scintilla.org` source drops with zero edits to upstream `scintilla/` or `lexilla/`, keeping upgrades mechanical and leaving the door open to upstreaming the port.
- **Modern Windows UI**: WinUI 3 Fluent chrome unified with Base16 color themes across both chrome and editor panes.

## Target Platforms & Build Requirements

- **Platforms**: Windows `x64` and `ARM64` (`Debug` and `Release`).
- **Toolchain**: Visual Studio 2026 (VS18, toolset `v145`) or later, run from a VS Developer Command Prompt / Developer PowerShell.
- **Automation**: [`just`](https://github.com/casey/just).
- **Packaging**: MSIS 3.x (for release installers).

## Status

Initial baseline and architecture planning stage. See [docs/PLAN.md](docs/PLAN.md) for the architecture, WinUI 3 build recipe, and milestone roadmap, and [AGENTS.md](AGENTS.md) for repository conventions.

## License

MIT — see [LICENSE](LICENSE). Upstream Scintilla and Lexilla remain under their original HPND license.
