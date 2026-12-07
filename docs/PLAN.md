# T27 & ScintillaWinUiPort — Architecture & Handover Plan

## 1. Vision & Non-Goals

**T27** is a modern, native C++20/WinUI 3 text editor ("SciTE on steroids") built for:
- **Editing speed**: instant startup, 60/120 Hz responsive typing and scrolling, zero Electron/WebView overhead.
- **Huge files**: multi-hundred-MB and multi-GB files remain openable, scrollable, searchable, and editable without freezing the UI.
- **Clean modern Windows UI**: Fluent WinUI 3 chrome (tabs, menus, scrollbars, popups, dialogs) unified with Base16 color themes across both chrome and editor panes.

**Explicit non-goals**:
- Not an IDE replacement, not an Electron app, and not an AI-agent shell.
- No edits to upstream `scintilla.org` source dumps.

---

## 2. Two-Layer Architecture

### Layer 1: `ScintillaWinUiPort` (`scintilla_winui/`)

A standalone WinUI 3 platform backend for Scintilla, structured to mirror upstream's `win32/`, `gtk/`, `cocoa/`, and `qt/` backends so it stays compatible with vanilla `scintilla.org` drops and can potentially be contributed upstream.

- **Upstream core (unmodified)**:
  - `upstream/scintilla/src/*.cxx` (Document, CellBuffer, Editor, EditView, MarginView, ScintillaBase, etc.)
  - `upstream/lexilla/` (100+ language lexers)
- **Renderer reuse**:
  - Reuse Scintilla's Direct2D + DirectWrite renderer (`SurfaceD2D.cxx` / `SurfaceD2D.h`). Direct2D + DirectWrite already handles text shaping, font fallback, ligatures, DPI, and alpha layers.
  - Render onto a **`SwapChainPanel`** backed by DXGI + `ID2D1DeviceContext` using `Present1` dirty rects.
  - **Why `SwapChainPanel` (and not `VirtualSurfaceImageSource`)**: `VirtualSurfaceImageSource` hits Direct2D texture-dimension limits on huge documents and adds tile-management complexity. A `SwapChainPanel` only ever allocates the **visible viewport** (~60 lines), keeping paint cost O(viewport) whether the file is 5 KB or 5 GB.
- **WinUI 3 Control (`ScintillaControl`)**:
  - `Grid` hosting the `SwapChainPanel` plus native WinUI 3 vertical and horizontal `ScrollBar`s wired to `SetVerticalScrollPos()` / `SetHorizontalScrollPos()`.
  - Direct C++ access to `Scintilla::ScintillaCall` for zero-overhead calls from T27.
- **Platform implementation (`Platform.h` + `ScintillaWinUI : public ScintillaBase`)**:
  - `Surface` / `Font`: adapted from `SurfaceD2D` (`ID2D1DeviceContext` + `IDWriteFactory`).
  - `Window`: lightweight wrapper over WinUI `FrameworkElement` / `UIElement`.
  - `ListBox` (autocomplete): WinUI `Popup` + `ListView`.
  - `Menu` (context menu): WinUI `MenuFlyout`.
  - CallTips: WinUI `Popup`.
  - Timers: `Microsoft::UI::Dispatching::DispatcherQueueTimer`.
  - Input: WinUI pointer/wheel/touch, `KeyDown` + `CharacterReceived`, focus management.
  - Clipboard & Drag/Drop: WinRT `DataPackage` / `Clipboard` (or Win32 clipboard where simpler).
  - IME / TSF (Phase 3): `Windows::UI::Text::Core::CoreTextEditContext` for CJK composition, dead keys, `Win+.` emoji picker, and touch keyboard.
  - Accessibility (Phase 3): custom `AutomationPeer`.

### Layer 2: `T27` (`t27/`)

The WinUI 3 editor application built directly in C++/WinRT on top of `ScintillaWinUiPort` + `Lexilla`:
- **Multi-document UI**: `TabView` (reorder, drag, close, dirty indicator), compact `MenuBar`, `StatusBar` (line/col, selection, encoding, EOL, lexer, file size).
- **Large-file architecture**:
  - 64-bit `Sci::Position` (`ptrdiff_t`) everywhere; never narrow to 32-bit `int`.
  - Async file loading via Scintilla's `ILoader` (`SCI_CREATELOADER` -> background chunked `AddData` -> `SCI_SETDOCPOINTER` on UI thread).
  - Configurable large-file threshold (e.g. 50–100 MB): automatically disable word-wrap and switch to lightweight/null lexing so editing stays instantaneous.
- **Search**: inline Find/Replace bar (incremental, regex, case/whole-word) + Find-in-Files panel.
- **Theming**: Base16 YAML palettes (same 20 palettes as `pserv6` / `SciteMe`) applied consistently to *both* WinUI 3 chrome and Scintilla panes, with explicit selection contrast (`SC_LAYER_UNDER_TEXT` + accent `base0D` alpha).
- **Configuration**: TOML via `toml++` (clean, typed, human-editable).
- **Testing**: automated GUI `--selftest` mode (inspired by `pserv6`) covering open, scroll, edit, theme switch, and large-file timing benchmarks.

---

## 3. Build Baseline & Proven WinUI 3 Recipe

Carried over from the proven `pserv6` and `SciteMe` build setups:
- **Toolchain**: Visual Studio 2026 (VS18, `VisualStudioVersion=18.0`, toolset `v145`), `.slnx` solution, explicit `.vcxproj` files, `just` command runner.
- **Platforms**: `x64` and `ARM64` (`Debug` and `Release`).
- **Outputs**: `bin\$(Platform)\$(Configuration)\` and `temp\$(Platform)\$(Configuration)\$(ProjectName)\`.
- **Unpackaged WinUI 3 (WinAppSDK 1.8) settings**:
  - `WindowsPackageType=None`, `WindowsAppSDKSelfContained=true`, `AppxPackage=false`, `DesktopCompatible=true`.
  - `NuGetTargetMoniker=native,Version=v0.0` (prevents NuGet from assuming UAP under `ApplicationType=Windows Store`).
  - Use component NuGet packages (`Microsoft.WindowsAppSDK.WinUI`, `Microsoft.WindowsAppSDK.Foundation`, `Microsoft.Windows.CppWinRT`, `Microsoft.Windows.SDK.BuildTools`, `Microsoft.Windows.ImplementationLibrary`) instead of the meta-package to avoid pulling ~38 MB of ML runtime.
  - Set `EnableUAC=true` and `UACExecutionLevel=AsInvoker` explicitly.
  - Include a `DedupClCompile` target before `WarnCompileDuplicatedFilename` to deduplicate `WindowsAppRuntimeAutoInitializer.cpp` added twice by WinAppSDK 1.8 Foundation.
- **Packaging**: MSIS 3.x (`C:\NGBT\MSIS\msis-3.x`) producing standalone x64/ARM64 MSIs and a multi-arch bundle `.exe`.

---

## 4. Milestones

### Milestone 0 — Scaffold & Upstream Drop-In
- Drop vanilla `scintilla` (5.7.0) and `lexilla` (5.6.0) under `upstream/`.
- Create `t27.slnx`, `T27.props`, `Lexilla.vcxproj`, `ScintillaWinUI.vcxproj`, and a minimal unpackaged WinUI 3 `T27.vcxproj` that builds and opens an empty Fluent window on `x64` and `ARM64`.
- Wire `just build`, `just run`, `just rebuild`, `just clean`.

### Milestone 1 — `ScintillaWinUiPort` MVP (Proof of Concept)
- Adapt `SurfaceD2D` to render onto a `SwapChainPanel` (`ID2D1DeviceContext` + `Present1` dirty rects + DPI/resize/device-lost handling).
- Implement `ScintillaWinUI : public ScintillaBase` + WinUI `ScrollBar`s.
- Wire pointer (click, drag-select, double/triple-click, wheel), keyboard (`KeyDown` + `CharacterReceived`), focus, `DispatcherQueueTimer` (caret blink, idle styling), and clipboard.
- Load Lexilla and verify syntax-highlighted C++ editing + Base16 theme rendering in T27.

### Milestone 2 — Daily-Driver T27 Editor
- `TabView` multi-file tabs, file open/save, encoding (UTF-8/UTF-16/BOM/ANSI) and EOL detection, external-change notification.
- Async `ILoader` background loading + automatic large-file mode (benchmark with 100 MB, 500 MB, and 2 GB+ files).
- Inline Find/Replace bar + Find-in-Files.
- WinUI `MenuFlyout` context menu, autocomplete `Popup`, CallTip `Popup`.
- Base16 theme picker + `toml++` settings persistence.
- `--selftest` GUI harness.

### Milestone 3 — Completeness & Release
- `CoreTextEditContext` for full IME, dead-key composition, and `Win+.` emoji picker.
- Drag-and-drop (files and text).
- Output/build tool pane (run external commands, jump to error line).
- UIA `AutomationPeer` basics.
- MSIS 3.x installers (`x64`, `ARM64`, multi-arch bundle) + optional Explorer "Edit with T27" integration.
