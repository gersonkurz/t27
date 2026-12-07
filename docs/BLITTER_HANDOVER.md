# Blitter + T27 Integration Handover

This document captures the architectural plan, reusable assets, and hard-won lessons from **T27** (`C:\Projects\t27`) to hand off to a fresh session working in **Blitter** (`C:\Projects\blitter-gemini`).

## 1. Strategic Goal

Merge T27's high-speed Scintilla/Lexilla text editor into **Blitter** so Blitter can operate seamlessly as:
- A classic dual-pane file manager (`Files | Files`),
- A native, instant-launch, multi-GB-capable editor + navigator (`Files | Editor`),
- A side-by-side editor (`Editor | Editor`), or
- A single-pane full-width editor (`Editor`) — all with customizable split ratios, native UI on both Windows (C++20/WinUI 3) and macOS (Swift/AppKit), and zero Electron/Qt overhead.

## 2. Phased Roadmap

Follow this order strictly — do not mix new feature invention with porting:

1. **Phase 1 — Tabs & Customizable Split in Blitter (Foundation)**
   - Add tab support per side/pane and customizable split ratios (persisted per layout/mode) in Blitter before embedding the editor.
   - Note: Blitter's current `CLAUDE.md` lists "Tabs" under *Not doing* for file lists; update that decision in `CLAUDE.md` and `spec/features.md` as part of Phase 1.
   - Design `BlitterModel::Workspace` so each side/pane has a **Pane Mode** (e.g., `Files` vs. `Editor`) and supports switching/splitting cleanly.
2. **Phase 2 — Blitter on Windows: Feature Parity with T27**
   - Import `upstream/scintilla` (5.7.0), `upstream/lexilla` (5.6.0), and `scintilla_winui/` (`ScintillaWinUiPort`) into Blitter's Windows solution.
   - Port T27's editor capabilities into Blitter's WinUI 3 app (`windows/BlitterApp`) while respecting `windows/scripts/check-boundaries.ps1`.
   - Achieve full parity with T27 as-is today (checklist in Section 4).
3. **Phase 3 — Blitter on macOS: Feature Parity**
   - Wire upstream `upstream/scintilla/cocoa/Scintilla/Scintilla.xcodeproj` (`ScintillaView` AppKit `NSView`, includes `module.modulemap`) and `upstream/lexilla/src/Lexilla/Lexilla.xcodeproj` into `Sources/BlitterApp`.
   - Implement the same editor commands, Base16->Scintilla styling, huge-file loading, Find/Replace, and Filter Lines against `BlitterModel` and `spec/features.md`.
4. **Phase 4 — Unified New Functionality**
   - Once both platforms are at parity, build combined workflows (project management, integrated Git diff/edit, MCP/CLI editor commands over Blitter's automation socket, etc.).

## 3. Reusable Assets in `C:\Projects\t27`

All of `C:\Projects\t27` is clean, built, verified (`Release|x64`, `Release|ARM64`, and `--selftest`), and pushed to `main` (`5687710`).

### 3.1 Vanilla Upstream Drop-ins (Read-Only)
- `upstream/scintilla/` — Vanilla Scintilla 5.7.0 from `scintilla.org` (includes `src/`, `include/`, `call/`, `cocoa/` with `Scintilla.xcodeproj` & `module.modulemap`).
- `upstream/lexilla/` — Vanilla Lexilla 5.6.0 from `scintilla.org` (includes `lexers/`, `lexlib/`, `src/` with `Lexilla.xcodeproj`).
- **Rule**: Keep `upstream/scintilla/` and `upstream/lexilla/` unmodified so future upstream upgrades remain mechanical drop-ins.

### 3.2 `scintilla_winui/` — Native WinUI 3 Scintilla Backend (`ScintillaWinUiPort`)
Zero dependency on `t27/` UI chrome, tabs, or settings. Ready to drop into `windows/` in Blitter as a static library (`ScintillaWinUI.vcxproj`) alongside `Lexilla.vcxproj`:
- `PlatWinUI.h/.cpp` — Scintilla `Platform.h` implementation (timers, clipboard, DPI, fonts).
- `SurfaceWinUI.h/.cpp` — Pure Direct2D / DirectWrite renderer (`FontDirectWrite` with cached ASCII glyph advances, aliased fill/clip for crisp 150% DPI rendering).
- `SwapChainRenderer.h/.cpp` — DXGI swap chain hosted on WinUI `SwapChainPanel`.
- `ScintillaWinUI.h/.cpp` — `ScintillaBase` subclass, pointer/keyboard/IME (`CoreTextEditContext` + UTF-16 surrogate pairs), mouse wheel, right-click `MenuFlyout`, scroll notification bridge.
- `ScintillaControl.h/.cpp` — Reusable WinUI 3 `UserControl` combining `SwapChainPanel` + native `ScrollBar`s and exposing `ScintillaCall` API.
- `PerfLog.h/.cpp` — Optional high-resolution frame/zoom/scroll perf logger (`--log`).

### 3.3 T27 Editor Subsystems (`t27/`)
- `t27/LexerRegistry.h/.cpp` — Pure C++20 language detection (by extension), keyword sets, and Base16 -> Scintilla style mapping across Lexilla lexers. Zero WinUI/Win32 dependencies (reusable on both Windows and macOS).
- `t27/FileLoader.h/.cpp` — Asynchronous background file loading via Scintilla's `ILoader` with automatic large-file guardrails (`DocumentOption::StylesNone | TextLarge` above threshold; loads 100 MB in ~95 ms with <0.2 ms jump-to-end).
- `t27/DocumentTab.h` — Per-document tab state (path, encoding, EOL, lexer, dirty flag, large-file mode, `isFiltered` / `filteredVisibleLines`, Scintilla document pointer `IDocumentEditable` / `CreateDocument` / `AddRefDocument` / `ReleaseDocument`).
- `t27/Theme.h/.cpp` — Base16 YAML parser + 23 built-in palettes (Blitter already has Base16 themes; reuse Blitter's theme engine and map its Base16 slots into `LexerRegistry::ApplyTheme`).
- `t27/WorkspaceTools.h/.cpp` — Find-in-Files and external command runner output streaming.
- `t27/MainWindow.xaml.cpp` — Reference implementation for:
  - Separate modeless always-on-top **Find (`Ctrl+F`)** and **Replace (`Ctrl+H`)** tool windows (`CreateModelessToolWindow`),
  - Full SciTE search options (`UnSlash` backslash transform, regex, whole word, match case, wrap around, search in selection, reverse direction, Mark All),
  - **Filter Lines** (`HideLines` / `ShowLines` in-place filtering + status badge),
  - Bottom/Right dockable Output/Find-in-Files pane,
  - `--selftest` automated verification harness.

## 4. Windows Editor Parity Checklist (T27 Baseline)

When Phase 2 is complete, Blitter on Windows should match all of these T27 capabilities:
- [ ] Multi-document editor tabs inside an editor pane (with dirty indicators, close confirmation, recent files MRU).
- [ ] Fast viewport-only rendering via `ScintillaWinUI` + Direct2D/DirectWrite + `SwapChainPanel`.
- [ ] Syntax highlighting via Lexilla (`LexerRegistry`) styled automatically from Blitter's active Base16 theme (live switching with no flicker).
- [ ] Font family selection (DirectWrite system font enumerator) and smooth `Ctrl+Wheel` / `Ctrl+=` / `Ctrl+-` / `Ctrl+0` zoom.
- [ ] Async background loading via Scintilla `ILoader` with automatic Large File Mode (`>threshold` disables lexing/wrap/undo-heavy overhead; verified on 100 MB+ and multi-GB files).
- [ ] Full Unicode / IME (`CoreTextEditContext`) and emoji / UTF-16 surrogate pair input.
- [ ] Separate modeless **Find (`Ctrl+F`)** and **Replace (`Ctrl+H`)** windows with SciTE options (Match case, Whole word, Regex, Transform backslash expressions, Wrap around, Search in selection, Reverse, Mark All).
- [ ] **Filter Lines** (hide non-matching lines in-place via `HideLines`, restore via `Show All` / `Clear Line Filter`, status bar `FILTERED (N / M lines)` badge).
- [ ] Right-click editor context menu (Cut, Copy, Paste, Select All, etc.) and drag-and-drop file opening.
- [ ] Dockable Output / Find-in-Files pane (bottom or right).
- [ ] Both `Release|x64` and `Release|ARM64` builds + MSIS 3.x packaging + automated `--selftest` coverage.

## 5. Fitting into Blitter's Architecture & Module Boundaries

Blitter enforces strict separation (`just check-boundaries` on macOS, `windows/scripts/check-boundaries.ps1` on Windows):
- **`BlitterCore` / `BlitterModel` / `BlitterGit`** must NEVER include AppKit, Cocoa, SwiftUI, WinUI, or Scintilla UI headers.
- Keep **pane mode, tab lists, split ratios, open buffer metadata, dirty state, filter state, and editor commands** in `BlitterModel`.
- Keep **`ScintillaControl` / `ScintillaWinUI` / `Lexilla`** (Windows) and **`ScintillaView` / `Lexilla`** (macOS) strictly in `BlitterApp` (or a dedicated `BlitterEditor` UI-layer module imported only by `BlitterApp`).
- **Focus & Keyboard Routing**: File list panes own bare-keystroke Quick Filter, `F5`/`F6`, `Space` (Quick Look), etc.; Editor panes own typing, `Tab`, `Del`, `Ctrl/Cmd+F`, `Ctrl/Cmd+H`. Provide a clear active-pane visual indicator and a dedicated shortcut to switch focus between panes.

## 6. Hard-Won Technical Gotchas (Do Not Re-Hit These)

1. **`PaintState::abandoned` dead-code / zoom flicker bug**: Fixed in `ScintillaWinUI.cpp` — when Scintilla sets `paintState == PaintState::abandoned` during a wrap/font-size/zoom change, you MUST clear the Direct2D backbuffer and re-run `Paint()` in the same frame loop, otherwise stale colored lines appear above text lines and zoom lags 200-500 ms.
2. **150% DPI fractional-pixel seams**: `SurfaceWinUI` uses `D2D1_ANTIALIAS_MODE_ALIASED` for fills/clips to eliminate horizontal hairlines between adjacent text lines at 125%/150% display scaling.
3. **Font zoom performance**: `FontDirectWrite` caches ASCII glyph advances so measuring lines during zoom/scroll avoids per-call DirectWrite layout overhead.
4. **64-bit positions everywhere**: Always use `Scintilla::Position` (`int64_t`), never narrow to 32-bit `int` (critical for >2 GB files).
5. **Scintilla `HideLines` contract**: Scintilla always keeps line `0` visible. Any `HideLines(start, end)` call must start at line `>= 1`.
6. **WinUI 3 XAML `KeyboardAccelerator` crash**: Never use numeric key values like `Key="188"` in XAML — WinUI throws `XamlParseException` (`0xC000027B`) at startup. Use `KeyboardAcceleratorTextOverride="Ctrl+,"` and handle the key in `PreviewKeyDown` instead.
7. **WinUI 3 unpackaged self-contained packaging**: Use component NuGet packages (`Microsoft.WindowsAppSDK.WinUI`, `Microsoft.WindowsAppSDK.Foundation`) with `WindowsPackageType=None` and `WindowsAppSDKSelfContained=true`.
8. **Toolchain & C++ standards**: VS 2026 (`v145`), `stdcpp20` for upstream Scintilla/Lexilla, `stdcpplatest` for `scintilla_winui` and the WinUI app; explicit file lists in `.vcxproj` (no wildcard globs).

## 7. Starting the Next Session in `C:\Projects\blitter-gemini`

Open a new session in `C:\Projects\blitter-gemini` and point it to this handover:

> Read `C:\Projects\t27\docs\BLITTER_HANDOVER.md` and Blitter's `CLAUDE.md` + `spec/features.md`. Let's design and start **Phase 1: Tabs and customizable split layout in Blitter** (before integrating the editor in Phase 2).
