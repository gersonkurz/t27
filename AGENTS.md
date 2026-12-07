# Repository Guidelines

## Project Purpose

**T27** is a native Windows C++/WinUI 3 text editor focused on editing speed and effortless handling of multi-gigabyte files. It is built on **ScintillaWinUiPort** — a native WinUI 3 platform backend for Scintilla paired with Lexilla.

Two core constraints govern the project:
1. **Editing speed and huge-file capability first** (fast startup, viewport-only rendering, async background loading via `ILoader`, automatic large-file guardrails).
2. **Vanilla upstream drop-in compatibility**: Scintilla and Lexilla releases from `scintilla.org` must drop in unmodified under `upstream/`. `ScintillaWinUiPort` is designed to mirror upstream's backend conventions (`win32/`, `gtk/`, `cocoa/`, `qt/` -> `winui/`) so upstream upgrades are mechanical and the port remains a realistic upstream contribution.

## Source Layout

```text
t27.slnx
T27.props
justfile
AGENTS.md
README.md
docs/
  PLAN.md
upstream/
  scintilla/          # Vanilla scintilla.org drop-in (read-only)
  lexilla/            # Vanilla scintilla.org drop-in (read-only)
scintilla_winui/      # ScintillaWinUiPort: WinUI 3 backend (Platform.h + ScintillaBase)
t27/                  # T27 WinUI 3 editor shell (C++/WinRT)
themes/               # Base16 YAML palettes
setup/                # MSIS 3.x installer manifests and bundle
bin/                  # Build outputs: bin/<Platform>/<Configuration>/
temp/                 # Intermediates: temp/<Platform>/<Configuration>/<Project>/
dist/                 # Staged release payloads
```

Treat `upstream/scintilla/` and `upstream/lexilla/` as read-only upstream dumps. Do not edit files under `upstream/` unless an upstream patch is explicitly approved and documented.

## Build System Rules

- **Compiler & IDE**: Visual Studio 2026 (VS18, `VisualStudioVersion=18.0`, toolset `v145`) or later.
- **Project format**: `.slnx` solution and explicit MSBuild `.vcxproj` files. Do not introduce CMake. Do not use wildcard source globs in `.vcxproj` files; keep file lists explicit for clean diffs across upstream upgrades.
- **C++ standard**: `stdcpp20` for upstream Scintilla/Lexilla; `stdcpplatest` for `scintilla_winui` and `t27`.
- **Target platforms**: `Debug|x64`, `Release|x64`, `Debug|ARM64`, and `Release|ARM64`. Defer x86 unless specifically needed.
- **Output layout**: `bin\$(Platform)\$(Configuration)\` for outputs and `temp\$(Platform)\$(Configuration)\$(ProjectName)\` for intermediates.
- **Automation**: Use `justfile` for routine build, test, and release workflows. Do not create PowerShell scripts. If scripting is needed beyond `just`, use Python 3.14+ via `uv`.
- **WinUI 3 packaging**: Unpackaged, self-contained Windows App SDK (`WindowsPackageType=None`, `WindowsAppSDKSelfContained=true`), using component NuGet packages (`Microsoft.WindowsAppSDK.WinUI`, `Microsoft.WindowsAppSDK.Foundation`) rather than the full meta-package.
- **Installers**: MSIS 3.x (`C:\NGBT\MSIS\msis-3.x`) producing x64 + ARM64 MSIs and a multi-architecture bundle `.exe`.

## Coding Style

- Prefer ASCII text files.
- Keep `scintilla_winui/` cleanly separated from `t27/` application logic — `scintilla_winui/` must have zero dependency on T27 UI chrome, settings, or tabs.
- Follow upstream Scintilla conventions inside `scintilla_winui/` (`Scintilla::Internal` namespace, `Platform.h` interfaces, 64-bit `Sci::Position` everywhere — never narrow positions to 32-bit `int`).
- Do not bypass the VS Developer shell guard in `justfile`; initialize the VS 2026 toolchain environment before building.

## Verification

- Verify `Debug` and `Release` builds on native architecture, and both `x64` and `ARM64` Release builds before release cuts.
- Build success alone does not verify UI behavior: exercise the GUI (and `--selftest` once implemented) after UI changes.
- Verify large-file behavior explicitly (multi-hundred-MB and >2 GB files) for any changes touching rendering, scrolling, loading, or lexing.

## Commit & PR Guidance

- Keep upstream imports and local wrapper/code changes in separate commits.
- Use concise imperative commit messages with a prefix (`upstream:`, `build:`, `winui:`, `editor:`, `theme:`, `setup:`, `docs:`, `test:`).
- Do not include agent advertising, co-author trailers, generated-by text, or promotional metadata in commit messages.
