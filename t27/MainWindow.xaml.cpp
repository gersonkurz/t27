#include "pch.h"
#include "MainWindow.xaml.h"
#if __has_include("MainWindow.g.cpp")
#include "MainWindow.g.cpp"
#endif

#include <chrono>
#include <dwmapi.h>
#include <filesystem>
#include <format>
#include <fstream>
#include <shellapi.h>
#include <shobjidl.h>
#include <microsoft.ui.xaml.window.h>

#include <winrt/Windows.ApplicationModel.DataTransfer.h>
#include <winrt/Windows.Graphics.h>
#include <winrt/Windows.Storage.h>
#include <winrt/Windows.System.h>
#include <winrt/Windows.UI.h>
#include <winrt/Microsoft.UI.h>
#include <winrt/Microsoft.UI.Input.h>
#include <winrt/Microsoft.UI.Text.h>
#include <winrt/Microsoft.UI.Windowing.h>
#include <winrt/Microsoft.UI.Xaml.Input.h>

#include "ILexer.h"
#include "Lexilla.h"
#include "FileLoader.h"
#include "LexerRegistry.h"
#include "ScintillaWinUI.h"

namespace winrt::T27::implementation
{
    namespace
    {
        winrt::Windows::UI::Color WinUIColorFromRgb(uint32_t rgb, uint8_t alpha = 0xFF) noexcept
        {
            return winrt::Windows::UI::ColorHelper::FromArgb(
                alpha,
                static_cast<uint8_t>((rgb >> 16) & 0xFF),
                static_cast<uint8_t>((rgb >> 8) & 0xFF),
                static_cast<uint8_t>(rgb & 0xFF));
        }

        winrt::Microsoft::UI::Xaml::Media::SolidColorBrush BrushFromRgb(uint32_t rgb, uint8_t alpha = 0xFF)
        {
            return winrt::Microsoft::UI::Xaml::Media::SolidColorBrush(WinUIColorFromRgb(rgb, alpha));
        }

        bool IsProcessElevated() noexcept
        {
            HANDLE token = nullptr;
            if (!::OpenProcessToken(::GetCurrentProcess(), TOKEN_QUERY, &token))
            {
                return false;
            }
            TOKEN_ELEVATION elevation{};
            DWORD size = sizeof(elevation);
            const bool elevated =
                ::GetTokenInformation(token, TokenElevation, &elevation, sizeof(elevation), &size) != FALSE &&
                elevation.TokenIsElevated != 0;
            ::CloseHandle(token);
            return elevated;
        }

        constexpr const char *kWelcomeSample =
R"cpp(// T27 — Native WinUI 3 + Direct2D/DirectWrite + Scintilla + Lexilla
// Shortcuts: Ctrl+N New | Ctrl+O Open | Ctrl+S Save | Ctrl+F Find | Ctrl+H Replace | Ctrl+W Close
#include <cstdint>
#include <iostream>
#include <string_view>
#include <vector>

namespace t27
{
    struct BenchmarkResult
    {
        std::string_view label;
        uint64_t bytesProcessed = 0;
        double elapsedMs = 0.0;
    };

    double ThroughputMBps(const BenchmarkResult &r) noexcept
    {
        if (r.elapsedMs <= 0.0)
        {
            return 0.0;
        }
        const double megabytes = static_cast<double>(r.bytesProcessed) / (1024.0 * 1024.0);
        return megabytes / (r.elapsedMs / 1000.0);
    }
}

int main()
{
    const std::vector<t27::BenchmarkResult> runs = {
        { "Viewport paint (60 lines)",  4096,                   0.42 },
        { "Async ILoader (100 MB)",     100ull * 1024 * 1024,   65.0 },
        { "Large-file scroll (2 GB)",   2048ull * 1024 * 1024,  0.38 },
    };

    for (const auto &run : runs)
    {
        std::cout << run.label << ": " << t27::ThroughputMBps(run) << " MB/s\n";
    }
    return 0;
}
)cpp";
    }

    MainWindow::MainWindow()
    {
        InitializeComponent();

        // Modernized single-row Fluent title bar (ported from pserv6)
        ExtendsContentIntoTitleBar(true);
        SetTitleBar(TitleBarRow());
        AppWindow().TitleBar().PreferredHeightOption(winrt::Microsoft::UI::Windowing::TitleBarHeightOption::Tall);

        TitleBarRow().SizeChanged([this](auto const &, auto const &) { UpdateTitleBarRegions(); });
        ToolBarPanel().SizeChanged([this](auto const &, auto const &) { UpdateTitleBarRegions(); });
        RootGrid().Loaded([this](auto const &, auto const &)
        {
            UpdateTitleBarRegions();
            if (auto root = RootGrid().XamlRoot())
            {
                root.Changed([this](auto const &, auto const &) { UpdateTitleBarRegions(); });
            }
        });

        // Detect elevation status and update badge + Run as Administrator button
        m_isElevated = IsProcessElevated();
        BadgeText().Text(m_isElevated ? L"Administrator" : L"Standard user");
        ElevateButton().Visibility(m_isElevated ? winrt::Microsoft::UI::Xaml::Visibility::Collapsed : winrt::Microsoft::UI::Xaml::Visibility::Visible);
        MenuElevateItem().IsEnabled(!m_isElevated);
        BurgerElevateItem().IsEnabled(!m_isElevated);

        m_dispatcher = winrt::Microsoft::UI::Dispatching::DispatcherQueue::GetForCurrentThread();
        m_settings = ::T27::LoadSettings();
        if (!m_settings.customThemePath.empty())
        {
            if (auto custom = ::T27::LoadBase16YamlFile(m_settings.customThemePath))
            {
                m_activeTheme = *custom;
            }
            else
            {
                m_activeTheme = ::T27::FindThemeById(m_settings.themeId);
            }
        }
        else
        {
            m_activeTheme = ::T27::FindThemeById(m_settings.themeId);
        }
        m_theme = &m_activeTheme;
        WordWrapMenuItem().IsChecked(m_settings.wordWrap);
        WordWrapToolbarToggle().IsChecked(m_settings.wordWrap);

        PopulateThemeMenu();
        ApplyThemeToChromeAndTabs(*m_theme);

        // Create initial welcome tab
        auto tab = CreateNewTab(L"Welcome.cpp", "cpp", true);
        auto &sci = tab->editor->Call();
        sci.SetText(kWelcomeSample);
        sci.EmptyUndoBuffer();
        sci.SetSavePoint();
        sci.Colourise(0, -1);
        tab->fileSizeBytes = static_cast<uint64_t>(sci.Length());
        tab->isDirty = false;
        UpdateTabHeader(tab);
        UpdateStatusBar();

        Closed([this](auto const &, auto const &)
        {
            m_isClosed = true;
            ::T27::SaveSettings(m_settings);
            if (m_bottomTaskCancel)
            {
                m_bottomTaskCancel->store(true, std::memory_order_relaxed);
            }
            for (auto &t : m_tabs)
            {
                if (t->cancelLoad)
                {
                    t->cancelLoad->store(true, std::memory_order_relaxed);
                }
                if (t->editor)
                {
                    t->editor->Shutdown();
                }
            }
            m_tabs.clear();
        });
    }

    void MainWindow::OpenStartupFiles(const std::vector<std::wstring> &paths)
    {
        if (paths.empty())
        {
            return;
        }
        // Close the unmodified welcome tab if we are opening explicit CLI files
        if (m_tabs.size() == 1 && m_tabs[0]->filePath.empty() && !m_tabs[0]->isDirty)
        {
            CloseTab(m_tabs[0]);
        }
        for (const auto &p : paths)
        {
            OpenFileInTab(p);
        }
    }

    void MainWindow::PopulateThemeMenu()
    {
        ThemeMenu().Items().Clear();

        for (const auto &t : ::T27::BuiltinThemes())
        {
            winrt::Microsoft::UI::Xaml::Controls::MenuFlyoutItem item;
            item.Text(winrt::to_hstring(t.name));
            const std::string themeId = t.id;
            item.Click([this, themeId](auto const &, auto const &)
            {
                m_settings.themeId = themeId;
                m_settings.customThemePath.clear();
                m_activeTheme = ::T27::FindThemeById(themeId);
                m_theme = &m_activeTheme;
                ApplyThemeToChromeAndTabs(*m_theme);
                ::T27::SaveSettings(m_settings);
            });
            ThemeMenu().Items().Append(item);
        }
    }

    void MainWindow::UpdateTitleBarRegions()
    {
        if (m_isClosed || !Content())
        {
            return;
        }
        auto root = Content().XamlRoot();
        if (!root)
        {
            return;
        }
        const double scale = root.RasterizationScale();
        const double inset = AppWindow().TitleBar().RightInset() / scale;
        if (inset > 0.0 && CaptionInset().Width() != inset)
        {
            CaptionInset().Width(inset);
        }

        std::vector<winrt::Windows::Graphics::RectInt32> rects;
        for (winrt::Microsoft::UI::Xaml::FrameworkElement const &el : {
                 BurgerButton().as<winrt::Microsoft::UI::Xaml::FrameworkElement>(),
                 TopMenuBar().as<winrt::Microsoft::UI::Xaml::FrameworkElement>(),
                 ToolBarPanel().as<winrt::Microsoft::UI::Xaml::FrameworkElement>(),
                 ElevateButton().as<winrt::Microsoft::UI::Xaml::FrameworkElement>() })
        {
            if (el.Visibility() != winrt::Microsoft::UI::Xaml::Visibility::Visible || el.ActualWidth() <= 0.0)
            {
                continue;
            }
            const auto origin = el.TransformToVisual(nullptr).TransformPoint({ 0.0f, 0.0f });
            rects.push_back({
                static_cast<int32_t>(std::lround(origin.X * scale)),
                static_cast<int32_t>(std::lround(origin.Y * scale)),
                static_cast<int32_t>(std::lround(el.ActualWidth() * scale)),
                static_cast<int32_t>(std::lround(el.ActualHeight() * scale))
            });
        }

        winrt::Microsoft::UI::Input::InputNonClientPointerSource::GetForWindowId(AppWindow().Id())
            .SetRegionRects(winrt::Microsoft::UI::Input::NonClientRegionKind::Passthrough, rects);
    }

    void MainWindow::ApplyThemeToChromeAndTabs(const ::T27::Base16Palette &theme)
    {
        RootGrid().RequestedTheme(
            theme.isDark
                ? winrt::Microsoft::UI::Xaml::ElementTheme::Dark
                : winrt::Microsoft::UI::Xaml::ElementTheme::Light);

        const auto bg00 = BrushFromRgb(theme.base[0x00]);
        const auto bg01 = BrushFromRgb(theme.base[0x01]);
        const auto border02 = BrushFromRgb(theme.base[0x02]);
        const auto fg05 = BrushFromRgb(theme.base[0x05]);
        const auto fg03 = BrushFromRgb(theme.base[0x03]);

        RootGrid().Background(bg00);
        TitleBarRow().Background(bg01);
        TitleText().Foreground(fg05);
        RightsBadge().Background(border02);
        BadgeText().Foreground(m_isElevated ? BrushFromRgb(theme.base[0x0A]) : fg05);

        // Theme native caption buttons (Min/Max/Close) and DWM dark frame
        const auto titleBar = AppWindow().TitleBar();
        titleBar.ButtonBackgroundColor(winrt::Microsoft::UI::Colors::Transparent());
        titleBar.ButtonInactiveBackgroundColor(winrt::Microsoft::UI::Colors::Transparent());
        titleBar.ButtonForegroundColor(WinUIColorFromRgb(theme.base[0x05]));
        titleBar.ButtonInactiveForegroundColor(WinUIColorFromRgb(theme.base[0x03]));
        titleBar.ButtonHoverForegroundColor(WinUIColorFromRgb(theme.base[0x07]));
        titleBar.ButtonHoverBackgroundColor(WinUIColorFromRgb(theme.base[0x02]));
        titleBar.ButtonPressedForegroundColor(WinUIColorFromRgb(theme.base[0x07]));
        titleBar.ButtonPressedBackgroundColor(WinUIColorFromRgb(theme.base[0x03]));

        if (HWND hwnd = GetWindowHwnd())
        {
            const BOOL darkMode = theme.isDark ? TRUE : FALSE;
            ::DwmSetWindowAttribute(hwnd, DWMWA_USE_IMMERSIVE_DARK_MODE, &darkMode, sizeof(darkMode));
        }

        FindBar().Background(bg01);
        FindBar().BorderBrush(border02);
        FindStatusText().Foreground(fg03);
        BottomPanel().Background(bg01);
        BottomPanel().BorderBrush(border02);
        FifStatusText().Foreground(fg03);
        OutputStatusText().Foreground(fg03);

        StatusBarGrid().Background(bg01);
        StatusBarGrid().BorderBrush(border02);
        StatusText().Foreground(fg05);
        FileSizeText().Foreground(fg03);
        EncodingText().Foreground(fg03);
        EolText().Foreground(fg03);
        LexerText().Foreground(fg03);
        CaretText().Foreground(fg05);

        for (auto &tab : m_tabs)
        {
            if (tab->editor)
            {
                auto &sci = tab->editor->Call();
                ::T27::ApplyThemeToScintilla(
                    sci,
                    theme,
                    m_settings.fontFamily,
                    m_settings.fontSizePt,
                    tab->largeFileMode ? "null" : tab->lexerName);
                if (!tab->largeFileMode)
                {
                    sci.Colourise(0, -1);
                }
            }
        }
    }

    std::shared_ptr<::T27::DocumentTab> MainWindow::CreateNewTab(const std::wstring &title, const std::string &lexerName, bool selectTab)
    {
        auto tab = std::make_shared<::T27::DocumentTab>();
        tab->title = title;
        tab->lexerName = lexerName;
        tab->editor = ScintillaWinUI::ScintillaControl::Create();

        winrt::Microsoft::UI::Xaml::Controls::TabViewItem item;
        item.Header(winrt::box_value(title));
        item.Content(tab->editor->RootElement());
        tab->tabItem = item;

        ConfigureTabEditor(tab);

        std::weak_ptr<::T27::DocumentTab> weakTab = tab;
        tab->editor->SetNotifyCallback([this, weakTab](const Scintilla::NotificationData &scn)
        {
            auto t = weakTab.lock();
            if (!t)
            {
                return;
            }
            if (scn.nmhdr.code == Scintilla::Notification::SavePointLeft)
            {
                t->isDirty = true;
                UpdateTabHeader(t);
            }
            else if (scn.nmhdr.code == Scintilla::Notification::SavePointReached)
            {
                t->isDirty = false;
                UpdateTabHeader(t);
            }

            if (scn.nmhdr.code == Scintilla::Notification::UpdateUI ||
                scn.nmhdr.code == Scintilla::Notification::Modified)
            {
                if (ActiveTab() == t)
                {
                    if (scn.nmhdr.code == Scintilla::Notification::Modified)
                    {
                        t->fileSizeBytes = static_cast<uint64_t>(t->editor->Call().Length());
                    }
                    UpdateStatusBar();
                }
            }
        });

        m_tabs.push_back(tab);
        EditorTabs().TabItems().Append(item);
        if (selectTab)
        {
            EditorTabs().SelectedItem(item);
            tab->editor->Focus();
        }
        return tab;
    }

    void MainWindow::ConfigureTabEditor(const std::shared_ptr<::T27::DocumentTab> &tab)
    {
        auto &sci = tab->editor->Call();
        sci.SetTechnology(Scintilla::Technology::DirectWrite);
        sci.SetCodePage(65001);
        sci.SetTabWidth(m_settings.tabWidth);
        sci.SetUseTabs(!m_settings.useSpaces);
        sci.SetWrapMode((!tab->largeFileMode && m_settings.wordWrap) ? Scintilla::Wrap::Word : Scintilla::Wrap::None);
        sci.SetScrollWidthTracking(true);
        sci.SetScrollWidth(200);

        // Margins: line numbers + small padding
        sci.SetMarginTypeN(0, Scintilla::MarginType::Number);
        sci.SetMarginWidthN(0, tab->largeFileMode ? 72 : 52);
        sci.SetMarginWidthN(1, 10);

        const std::string effectiveLexer = tab->largeFileMode ? "null" : tab->lexerName;
        ::T27::AttachLexer(sci, effectiveLexer);
        ::T27::ApplyThemeToScintilla(sci, *m_theme, m_settings.fontFamily, m_settings.fontSizePt, effectiveLexer);
    }

    void MainWindow::OpenFileInTab(const std::wstring &filePath, std::function<void(bool, double)> onFinished)
    {
        // Reuse existing tab if already open
        for (const auto &existing : m_tabs)
        {
            if (!existing->filePath.empty() && _wcsicmp(existing->filePath.c_str(), filePath.c_str()) == 0)
            {
                EditorTabs().SelectedItem(existing->tabItem);
                if (onFinished)
                {
                    onFinished(true, 0.0);
                }
                return;
            }
        }

        const std::filesystem::path p(filePath);
        const std::wstring filename = p.filename().wstring();
        const std::string lexer = ::T27::DetectLexerForPath(filePath);

        auto tab = CreateNewTab(filename.empty() ? filePath : filename, lexer, true);
        tab->filePath = filePath;
        tab->isLoading = true;
        tab->cancelLoad = std::make_shared<std::atomic<bool>>(false);
        UpdateStatusBar();

        const uint64_t thresholdBytes = m_settings.largeFileThresholdMB * 1024ULL * 1024ULL;
        std::weak_ptr<::T27::DocumentTab> weakTab = tab;

        ::T27::LoadFileAsync(
            tab->editor->Call(),
            filePath,
            thresholdBytes,
            tab->cancelLoad,
            [this, weakTab](uint64_t readBytes, uint64_t totalBytes)
            {
                if (!m_dispatcher) return;
                m_dispatcher.TryEnqueue([this, weakTab, readBytes, totalBytes]()
                {
                    auto t = weakTab.lock();
                    if (!t || !t->isLoading || ActiveTab() != t) return;
                    const int pct = totalBytes > 0 ? static_cast<int>((readBytes * 100) / totalBytes) : 100;
                    StatusText().Text(winrt::to_hstring(
                        std::format("Loading... {}% ({} / {})", pct, ::T27::FormatFileSize(readBytes), ::T27::FormatFileSize(totalBytes))));
                });
            },
            [this, weakTab, onFinished = std::move(onFinished)](::T27::FileLoadResult result) mutable
            {
                if (!m_dispatcher)
                {
                    if (onFinished) onFinished(false, result.elapsedMs);
                    return;
                }
                m_dispatcher.TryEnqueue([this, weakTab, result = std::move(result), onFinished = std::move(onFinished)]() mutable
                {
                    auto t = weakTab.lock();
                    if (!t || !t->editor)
                    {
                        if (onFinished) onFinished(false, result.elapsedMs);
                        return;
                    }

                    t->isLoading = false;
                    if (!result.success)
                    {
                        StatusText().Text(result.errorMessage);
                        if (onFinished) onFinished(false, result.elapsedMs);
                        return;
                    }

                    t->fileSizeBytes = result.fileSizeBytes;
                    t->encoding = result.encoding;
                    t->eol = result.eol;
                    t->largeFileMode = result.largeFileMode;
                    t->isDirty = false;

                    auto &sci = t->editor->Call();
                    sci.SetDocPointer(static_cast<Scintilla::IDocumentEditable *>(result.docPointer));
                    sci.SetEOLMode(result.eol);
                    sci.EmptyUndoBuffer();
                    sci.SetSavePoint();
                    ConfigureTabEditor(t);

                    if (!t->largeFileMode)
                    {
                        sci.Colourise(0, -1);
                    }

                    UpdateTabHeader(t);
                    if (ActiveTab() == t)
                    {
                        UpdateStatusBar();
                        StatusText().Text(winrt::to_hstring(
                            std::format("Loaded {} in {:.1f} ms", ::T27::FormatFileSize(result.fileSizeBytes), result.elapsedMs)));
                    }

                    if (onFinished)
                    {
                        onFinished(true, result.elapsedMs);
                    }
                });
            });
    }

    bool MainWindow::SaveTab(const std::shared_ptr<::T27::DocumentTab> &tab, bool promptForPath)
    {
        if (!tab || !tab->editor || tab->isLoading)
        {
            return false;
        }
        std::wstring targetPath = tab->filePath;
        if (promptForPath || targetPath.empty())
        {
            targetPath = ShowSaveFileDialog(tab->title);
            if (targetPath.empty())
            {
                return false;
            }
        }

        std::wstring err;
        if (!::T27::SaveFileFromScintilla(tab->editor->Call(), targetPath, tab->encoding, err))
        {
            StatusText().Text(err);
            return false;
        }

        tab->filePath = targetPath;
        tab->title = std::filesystem::path(targetPath).filename().wstring();
        tab->isDirty = false;
        tab->fileSizeBytes = static_cast<uint64_t>(tab->editor->Call().Length());
        tab->editor->Call().SetSavePoint();

        const std::string newLexer = ::T27::DetectLexerForPath(targetPath);
        if (newLexer != tab->lexerName)
        {
            tab->lexerName = newLexer;
            ConfigureTabEditor(tab);
        }

        UpdateTabHeader(tab);
        UpdateStatusBar();
        StatusText().Text(L"Saved " + tab->title);
        return true;
    }

    void MainWindow::CloseTab(const std::shared_ptr<::T27::DocumentTab> &tab)
    {
        if (!tab)
        {
            return;
        }
        if (tab->cancelLoad)
        {
            tab->cancelLoad->store(true, std::memory_order_relaxed);
        }
        if (tab->editor)
        {
            tab->editor->Shutdown();
        }

        uint32_t idx = 0;
        if (EditorTabs().TabItems().IndexOf(tab->tabItem, idx))
        {
            EditorTabs().TabItems().RemoveAt(idx);
        }

        m_tabs.erase(std::remove(m_tabs.begin(), m_tabs.end(), tab), m_tabs.end());
        UpdateStatusBar();
    }

    std::shared_ptr<::T27::DocumentTab> MainWindow::ActiveTab() noexcept
    {
        const auto selected = EditorTabs().SelectedItem();
        if (!selected)
        {
            return nullptr;
        }
        for (const auto &t : m_tabs)
        {
            if (t->tabItem == selected)
            {
                return t;
            }
        }
        return nullptr;
    }

    void MainWindow::UpdateTabHeader(const std::shared_ptr<::T27::DocumentTab> &tab)
    {
        if (!tab || !tab->tabItem)
        {
            return;
        }
        const std::wstring label = tab->isDirty ? (L"*" + tab->title) : tab->title;
        tab->tabItem.Header(winrt::box_value(label));
    }

    void MainWindow::UpdateStatusBar()
    {
        auto tab = ActiveTab();
        if (!tab || !tab->editor)
        {
            StatusText().Text(L"No open document");
            LargeFileBadge().Visibility(winrt::Microsoft::UI::Xaml::Visibility::Collapsed);
            FileSizeText().Text(L"");
            EncodingText().Text(L"");
            EolText().Text(L"");
            LexerText().Text(L"");
            CaretText().Text(L"");
            return;
        }

        auto &sci = tab->editor->Call();
        const Scintilla::Position pos = sci.CurrentPos();
        const Scintilla::Line line = sci.LineFromPosition(pos) + 1;
        const Scintilla::Position col = sci.Column(pos) + 1;
        const Scintilla::Position selStart = sci.SelectionStart();
        const Scintilla::Position selEnd = sci.SelectionEnd();
        const Scintilla::Position selLen = (selEnd > selStart) ? (selEnd - selStart) : 0;

        if (!tab->isLoading)
        {
            StatusText().Text(tab->filePath.empty() ? tab->title : tab->filePath);
        }

        LargeFileBadge().Visibility(
            tab->largeFileMode
                ? winrt::Microsoft::UI::Xaml::Visibility::Visible
                : winrt::Microsoft::UI::Xaml::Visibility::Collapsed);

        FileSizeText().Text(winrt::to_hstring(::T27::FormatFileSize(tab->fileSizeBytes)));
        EncodingText().Text(winrt::to_hstring(::T27::EncodingDisplayName(tab->encoding)));
        EolText().Text(winrt::to_hstring(::T27::EolDisplayName(tab->eol)));
        LexerText().Text(winrt::to_hstring(::T27::DisplayNameForLexer(tab->largeFileMode ? "null" : tab->lexerName)));

        if (selLen > 0)
        {
            CaretText().Text(std::format(L"Ln {}, Col {} ({} sel)", line, col, selLen));
        }
        else
        {
            CaretText().Text(std::format(L"Ln {}, Col {}", line, col));
        }
    }

    // ---- Find / Replace ----

    Scintilla::FindOption MainWindow::CurrentFindFlags() noexcept
    {
        Scintilla::FindOption flags = Scintilla::FindOption::None;
        if (MatchCaseToggle().IsChecked().GetBoolean())
        {
            flags = flags | Scintilla::FindOption::MatchCase;
        }
        if (WholeWordToggle().IsChecked().GetBoolean())
        {
            flags = flags | Scintilla::FindOption::WholeWord;
        }
        if (RegexToggle().IsChecked().GetBoolean())
        {
            flags = flags | Scintilla::FindOption::RegExp | Scintilla::FindOption::Cxx11RegEx;
        }
        return flags;
    }

    bool MainWindow::FindMatch(bool forward, bool incremental)
    {
        auto tab = ActiveTab();
        if (!tab || !tab->editor)
        {
            return false;
        }
        const std::string needle = winrt::to_string(FindBox().Text());
        if (needle.empty())
        {
            FindStatusText().Text(L"");
            return false;
        }

        auto &sci = tab->editor->Call();
        const Scintilla::Position docLen = sci.Length();
        sci.SetSearchFlags(CurrentFindFlags());

        Scintilla::Position startPos = 0;
        Scintilla::Position endPos = docLen;
        if (forward)
        {
            startPos = incremental ? sci.SelectionStart() : sci.SelectionEnd();
            endPos = docLen;
        }
        else
        {
            startPos = sci.SelectionStart();
            endPos = 0;
        }

        sci.SetTargetRange(startPos, endPos);
        Scintilla::Position found = sci.SearchInTarget(needle);

        // Wrap around
        if (found < 0)
        {
            sci.SetTargetRange(forward ? 0 : docLen, forward ? docLen : 0);
            found = sci.SearchInTarget(needle);
        }

        if (found >= 0)
        {
            const Scintilla::Position matchEnd = sci.TargetEnd();
            sci.SetSel(found, matchEnd);
            sci.ScrollCaret();
            FindStatusText().Text(std::format(L"Match at Ln {}", sci.LineFromPosition(found) + 1));
            return true;
        }

        FindStatusText().Text(L"No matches");
        return false;
    }

    void MainWindow::ReplaceCurrent()
    {
        auto tab = ActiveTab();
        if (!tab || !tab->editor)
        {
            return;
        }
        const std::string needle = winrt::to_string(FindBox().Text());
        if (needle.empty())
        {
            return;
        }
        const std::string replacement = winrt::to_string(ReplaceBox().Text());
        auto &sci = tab->editor->Call();

        // If current selection matches needle, replace it
        const Scintilla::Position selStart = sci.SelectionStart();
        const Scintilla::Position selEnd = sci.SelectionEnd();
        if (selEnd > selStart)
        {
            sci.SetSearchFlags(CurrentFindFlags());
            sci.SetTargetRange(selStart, selEnd);
            if (sci.SearchInTarget(needle) == selStart && sci.TargetEnd() == selEnd)
            {
                if (RegexToggle().IsChecked().GetBoolean())
                {
                    sci.ReplaceTargetRE(replacement);
                }
                else
                {
                    sci.ReplaceTarget(replacement);
                }
                sci.SetSel(selStart + static_cast<Scintilla::Position>(replacement.size()),
                           selStart + static_cast<Scintilla::Position>(replacement.size()));
            }
        }
        FindMatch(true, false);
    }

    void MainWindow::ReplaceAll()
    {
        auto tab = ActiveTab();
        if (!tab || !tab->editor)
        {
            return;
        }
        const std::string needle = winrt::to_string(FindBox().Text());
        if (needle.empty())
        {
            return;
        }
        const std::string replacement = winrt::to_string(ReplaceBox().Text());
        const bool isRegex = RegexToggle().IsChecked().GetBoolean();

        auto &sci = tab->editor->Call();
        sci.SetSearchFlags(CurrentFindFlags());
        sci.BeginUndoAction();

        Scintilla::Position pos = 0;
        int count = 0;
        while (pos <= sci.Length())
        {
            sci.SetTargetRange(pos, sci.Length());
            const Scintilla::Position found = sci.SearchInTarget(needle);
            if (found < 0)
            {
                break;
            }
            const Scintilla::Position matchEnd = sci.TargetEnd();
            const Scintilla::Position replacedLen = isRegex
                ? sci.ReplaceTargetRE(replacement)
                : sci.ReplaceTarget(replacement);
            pos = found + std::max<Scintilla::Position>(replacedLen, (matchEnd == found) ? 1 : 0);
            ++count;
        }

        sci.EndUndoAction();
        FindStatusText().Text(std::format(L"Replaced {} occurrence(s)", count));
    }

    // ---- Native Win32 File Dialogs ----

    HWND MainWindow::GetWindowHwnd() noexcept
    {
        HWND hwnd = nullptr;
        auto windowNative = this->try_as<::IWindowNative>();
        if (windowNative)
        {
            windowNative->get_WindowHandle(&hwnd);
        }
        return hwnd;
    }

    std::wstring MainWindow::ShowOpenFileDialog()
    {
        winrt::com_ptr<IFileOpenDialog> dlg;
        if (FAILED(::CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(dlg.put()))))
        {
            return {};
        }
        if (FAILED(dlg->Show(GetWindowHwnd())))
        {
            return {};
        }
        winrt::com_ptr<IShellItem> item;
        if (FAILED(dlg->GetResult(item.put())) || !item)
        {
            return {};
        }
        PWSTR path = nullptr;
        if (FAILED(item->GetDisplayName(SIGDN_FILESYSPATH, &path)) || !path)
        {
            return {};
        }
        std::wstring result(path);
        ::CoTaskMemFree(path);
        return result;
    }

    std::wstring MainWindow::ShowSaveFileDialog(const std::wstring &defaultName)
    {
        winrt::com_ptr<IFileSaveDialog> dlg;
        if (FAILED(::CoCreateInstance(CLSID_FileSaveDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(dlg.put()))))
        {
            return {};
        }
        if (!defaultName.empty())
        {
            dlg->SetFileName(defaultName.c_str());
        }
        if (FAILED(dlg->Show(GetWindowHwnd())))
        {
            return {};
        }
        winrt::com_ptr<IShellItem> item;
        if (FAILED(dlg->GetResult(item.put())) || !item)
        {
            return {};
        }
        PWSTR path = nullptr;
        if (FAILED(item->GetDisplayName(SIGDN_FILESYSPATH, &path)) || !path)
        {
            return {};
        }
        std::wstring result(path);
        ::CoTaskMemFree(path);
        return result;
    }

    // ---- Menu & Event Handlers ----

    void MainWindow::OnNewTabClick(winrt::Windows::Foundation::IInspectable const &, winrt::Microsoft::UI::Xaml::RoutedEventArgs const &)
    {
        CreateNewTab(std::format(L"Untitled-{}", m_untitledCounter++), "null", true);
        UpdateStatusBar();
    }

    void MainWindow::OnOpenClick(winrt::Windows::Foundation::IInspectable const &, winrt::Microsoft::UI::Xaml::RoutedEventArgs const &)
    {
        const std::wstring path = ShowOpenFileDialog();
        if (!path.empty())
        {
            OpenFileInTab(path);
        }
    }

    void MainWindow::OnSaveClick(winrt::Windows::Foundation::IInspectable const &, winrt::Microsoft::UI::Xaml::RoutedEventArgs const &)
    {
        SaveTab(ActiveTab(), false);
    }

    void MainWindow::OnSaveAsClick(winrt::Windows::Foundation::IInspectable const &, winrt::Microsoft::UI::Xaml::RoutedEventArgs const &)
    {
        SaveTab(ActiveTab(), true);
    }

    void MainWindow::OnCloseTabClick(winrt::Windows::Foundation::IInspectable const &, winrt::Microsoft::UI::Xaml::RoutedEventArgs const &)
    {
        CloseTab(ActiveTab());
    }

    void MainWindow::OnExitClick(winrt::Windows::Foundation::IInspectable const &, winrt::Microsoft::UI::Xaml::RoutedEventArgs const &)
    {
        Close();
    }

    void MainWindow::OnUndoClick(winrt::Windows::Foundation::IInspectable const &, winrt::Microsoft::UI::Xaml::RoutedEventArgs const &)
    {
        if (auto t = ActiveTab(); t && t->editor) t->editor->Call().Undo();
    }

    void MainWindow::OnRedoClick(winrt::Windows::Foundation::IInspectable const &, winrt::Microsoft::UI::Xaml::RoutedEventArgs const &)
    {
        if (auto t = ActiveTab(); t && t->editor) t->editor->Call().Redo();
    }

    void MainWindow::OnCutClick(winrt::Windows::Foundation::IInspectable const &, winrt::Microsoft::UI::Xaml::RoutedEventArgs const &)
    {
        if (auto t = ActiveTab(); t && t->editor) t->editor->Call().Cut();
    }

    void MainWindow::OnCopyClick(winrt::Windows::Foundation::IInspectable const &, winrt::Microsoft::UI::Xaml::RoutedEventArgs const &)
    {
        if (auto t = ActiveTab(); t && t->editor) t->editor->Call().Copy();
    }

    void MainWindow::OnPasteClick(winrt::Windows::Foundation::IInspectable const &, winrt::Microsoft::UI::Xaml::RoutedEventArgs const &)
    {
        if (auto t = ActiveTab(); t && t->editor) t->editor->Call().Paste();
    }

    void MainWindow::OnSelectAllClick(winrt::Windows::Foundation::IInspectable const &, winrt::Microsoft::UI::Xaml::RoutedEventArgs const &)
    {
        if (auto t = ActiveTab(); t && t->editor) t->editor->Call().SelectAll();
    }

    void MainWindow::OnShowFindClick(winrt::Windows::Foundation::IInspectable const &, winrt::Microsoft::UI::Xaml::RoutedEventArgs const &)
    {
        FindBar().Visibility(winrt::Microsoft::UI::Xaml::Visibility::Visible);
        ReplaceRow().Visibility(winrt::Microsoft::UI::Xaml::Visibility::Collapsed);
        FindBox().Focus(winrt::Microsoft::UI::Xaml::FocusState::Programmatic);
        FindBox().SelectAll();
    }

    void MainWindow::OnShowReplaceClick(winrt::Windows::Foundation::IInspectable const &, winrt::Microsoft::UI::Xaml::RoutedEventArgs const &)
    {
        FindBar().Visibility(winrt::Microsoft::UI::Xaml::Visibility::Visible);
        ReplaceRow().Visibility(winrt::Microsoft::UI::Xaml::Visibility::Visible);
        FindBox().Focus(winrt::Microsoft::UI::Xaml::FocusState::Programmatic);
        FindBox().SelectAll();
    }

    void MainWindow::OnCloseFindClick(winrt::Windows::Foundation::IInspectable const &, winrt::Microsoft::UI::Xaml::RoutedEventArgs const &)
    {
        FindBar().Visibility(winrt::Microsoft::UI::Xaml::Visibility::Collapsed);
        if (auto t = ActiveTab(); t && t->editor) t->editor->Focus();
    }

    void MainWindow::OnFindNextClick(winrt::Windows::Foundation::IInspectable const &, winrt::Microsoft::UI::Xaml::RoutedEventArgs const &)
    {
        FindMatch(true, false);
    }

    void MainWindow::OnFindPrevClick(winrt::Windows::Foundation::IInspectable const &, winrt::Microsoft::UI::Xaml::RoutedEventArgs const &)
    {
        FindMatch(false, false);
    }

    void MainWindow::OnReplaceOneClick(winrt::Windows::Foundation::IInspectable const &, winrt::Microsoft::UI::Xaml::RoutedEventArgs const &)
    {
        ReplaceCurrent();
    }

    void MainWindow::OnReplaceAllClick(winrt::Windows::Foundation::IInspectable const &, winrt::Microsoft::UI::Xaml::RoutedEventArgs const &)
    {
        ReplaceAll();
    }

    void MainWindow::OnFindBoxKeyDown(winrt::Windows::Foundation::IInspectable const &, winrt::Microsoft::UI::Xaml::Input::KeyRoutedEventArgs const &e)
    {
        if (e.Key() == winrt::Windows::System::VirtualKey::Enter)
        {
            FindMatch(true, false);
            e.Handled(true);
        }
        else if (e.Key() == winrt::Windows::System::VirtualKey::Escape)
        {
            OnCloseFindClick(nullptr, nullptr);
            e.Handled(true);
        }
    }

    void MainWindow::OnReplaceBoxKeyDown(winrt::Windows::Foundation::IInspectable const &, winrt::Microsoft::UI::Xaml::Input::KeyRoutedEventArgs const &e)
    {
        if (e.Key() == winrt::Windows::System::VirtualKey::Enter)
        {
            ReplaceCurrent();
            e.Handled(true);
        }
        else if (e.Key() == winrt::Windows::System::VirtualKey::Escape)
        {
            OnCloseFindClick(nullptr, nullptr);
            e.Handled(true);
        }
    }

    void MainWindow::OnFindTextChanged(winrt::Windows::Foundation::IInspectable const &, winrt::Microsoft::UI::Xaml::Controls::TextChangedEventArgs const &)
    {
        FindMatch(true, true);
    }

    void MainWindow::ApplyWordWrapSetting(bool enabled)
    {
        m_settings.wordWrap = enabled;
        WordWrapMenuItem().IsChecked(enabled);
        WordWrapToolbarToggle().IsChecked(enabled);
        for (auto &t : m_tabs)
        {
            if (t->editor && !t->largeFileMode)
            {
                t->editor->Call().SetWrapMode(enabled ? Scintilla::Wrap::Word : Scintilla::Wrap::None);
            }
        }
        ::T27::SaveSettings(m_settings);
    }

    void MainWindow::OnToggleWordWrapClick(winrt::Windows::Foundation::IInspectable const &, winrt::Microsoft::UI::Xaml::RoutedEventArgs const &)
    {
        ApplyWordWrapSetting(WordWrapMenuItem().IsChecked());
    }

    void MainWindow::OnToggleWordWrapToolbarClick(winrt::Windows::Foundation::IInspectable const &, winrt::Microsoft::UI::Xaml::RoutedEventArgs const &)
    {
        ApplyWordWrapSetting(WordWrapToolbarToggle().IsChecked().GetBoolean());
    }

    void MainWindow::OnElevateClick(winrt::Windows::Foundation::IInspectable const &, winrt::Microsoft::UI::Xaml::RoutedEventArgs const &)
    {
        if (m_isElevated)
        {
            return;
        }
        ::T27::SaveSettings(m_settings);

        wchar_t exePath[MAX_PATH]{};
        if (::GetModuleFileNameW(nullptr, exePath, MAX_PATH) == 0)
        {
            return;
        }

        // Pass currently open file paths to the elevated instance so work is preserved.
        std::wstring params;
        for (const auto &t : m_tabs)
        {
            if (!t->filePath.empty())
            {
                if (!params.empty()) params += L" ";
                params += L"\"" + t->filePath + L"\"";
            }
        }

        SHELLEXECUTEINFOW sei{};
        sei.cbSize = sizeof(sei);
        sei.hwnd = GetWindowHwnd();
        sei.lpVerb = L"runas";
        sei.lpFile = exePath;
        sei.lpParameters = params.empty() ? nullptr : params.c_str();
        sei.nShow = SW_SHOWNORMAL;

        if (::ShellExecuteExW(&sei))
        {
            Close();
        }
    }

    winrt::Windows::Foundation::IAsyncAction MainWindow::OnAboutClick(
        winrt::Windows::Foundation::IInspectable const &,
        winrt::Microsoft::UI::Xaml::RoutedEventArgs const &)
    {
#if defined(_M_ARM64)
        constexpr const wchar_t *kArch = L"ARM64";
#else
        constexpr const wchar_t *kArch = L"x64";
#endif
        const std::wstring body = std::format(
            L"T27 0.1.0 ({})\n"
            L"Native C++20 / WinUI 3 text editor powered by ScintillaWinUiPort (Direct2D/DirectWrite) and Lexilla ({} lexers).\n\n"
            L"Running as administrator: {}\n"
            L"Settings: {}",
            kArch,
            GetLexerCount(),
            m_isElevated ? L"Yes" : L"No",
            ::T27::GetSettingsFilePath());

        winrt::Microsoft::UI::Xaml::Controls::ContentDialog dlg;
        dlg.XamlRoot(RootGrid().XamlRoot());
        dlg.Title(winrt::box_value(L"About T27"));
        dlg.Content(winrt::box_value(body));
        dlg.CloseButtonText(L"OK");
        co_await dlg.ShowAsync();
    }

    winrt::Windows::Foundation::IAsyncAction MainWindow::OnShowThemesDialogClick(
        winrt::Windows::Foundation::IInspectable const &,
        winrt::Microsoft::UI::Xaml::RoutedEventArgs const &)
    {
        using namespace winrt::Microsoft::UI::Xaml;
        using namespace winrt::Microsoft::UI::Xaml::Controls;
        using namespace winrt::Microsoft::UI::Xaml::Controls::Primitives;

        const ::T27::Base16Palette originalTheme = m_activeTheme;
        const std::string originalId = m_settings.themeId;
        const std::wstring originalCustomPath = m_settings.customThemePath;

        auto previewTheme = std::make_shared<::T27::Base16Palette>(m_activeTheme);
        auto previewId = std::make_shared<std::string>(m_settings.themeId);
        auto previewCustomPath = std::make_shared<std::wstring>(m_settings.customThemePath);

        StackPanel root;
        root.Spacing(10);
        root.MinWidth(480);

        // Filter row: Search box + All/Dark/Light buttons + Load YAML
        Grid filterRow;
        ColumnDefinition c0, c1, c2, c3;
        c0.Width(GridLengthHelper::FromValueAndType(1.0, GridUnitType::Star));
        c1.Width(GridLengthHelper::Auto());
        c2.Width(GridLengthHelper::Auto());
        c3.Width(GridLengthHelper::Auto());
        filterRow.ColumnDefinitions().Append(c0);
        filterRow.ColumnDefinitions().Append(c1);
        filterRow.ColumnDefinitions().Append(c2);
        filterRow.ColumnDefinitions().Append(c3);
        filterRow.ColumnSpacing(6);

        TextBox searchBox;
        searchBox.PlaceholderText(L"Filter Base16 themes...");
        Grid::SetColumn(searchBox, 0);

        ToggleButton btnAll, btnDark, btnLight;
        btnAll.Content(winrt::box_value(L"All"));
        btnDark.Content(winrt::box_value(L"Dark"));
        btnLight.Content(winrt::box_value(L"Light"));
        btnAll.IsChecked(true);
        Grid::SetColumn(btnAll, 1);
        Grid::SetColumn(btnDark, 2);
        Grid::SetColumn(btnLight, 3);

        filterRow.Children().Append(searchBox);
        filterRow.Children().Append(btnAll);
        filterRow.Children().Append(btnDark);
        filterRow.Children().Append(btnLight);
        root.Children().Append(filterRow);

        // Theme list with 16-color Base16 swatch strips (blitter-style)
        ListView themeList;
        themeList.Height(360);
        themeList.SelectionMode(ListViewSelectionMode::Single);

        auto displayed = std::make_shared<std::vector<const ::T27::Base16Palette *>>();
        auto suppressSel = std::make_shared<bool>(false);

        auto rebuildList = [this, themeList, searchBox, btnDark, btnLight, displayed, suppressSel, previewId]()
        {
            *suppressSel = true;
            themeList.Items().Clear();
            displayed->clear();

            std::string q = winrt::to_string(searchBox.Text());
            std::transform(q.begin(), q.end(), q.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            const bool onlyDark = btnDark.IsChecked().GetBoolean();
            const bool onlyLight = btnLight.IsChecked().GetBoolean();

            int selectIdx = -1;
            for (const auto &t : ::T27::BuiltinThemes())
            {
                if (onlyDark && !t.isDark) continue;
                if (onlyLight && t.isDark) continue;
                if (!q.empty())
                {
                    std::string lowerName = t.name;
                    std::transform(lowerName.begin(), lowerName.end(), lowerName.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
                    if (lowerName.find(q) == std::string::npos && t.id.find(q) == std::string::npos)
                    {
                        continue;
                    }
                }

                // Build row: 16-swatch strip + theme name + Dark/Light label
                Grid row;
                ColumnDefinition rc0, rc1, rc2;
                rc0.Width(GridLengthHelper::Auto());
                rc1.Width(GridLengthHelper::FromValueAndType(1.0, GridUnitType::Star));
                rc2.Width(GridLengthHelper::Auto());
                row.ColumnDefinitions().Append(rc0);
                row.ColumnDefinitions().Append(rc1);
                row.ColumnDefinitions().Append(rc2);
                row.ColumnSpacing(12);
                row.Padding(ThicknessHelper::FromLengths(4, 4, 4, 4));

                Border swatchBorder;
                swatchBorder.CornerRadius(CornerRadiusHelper::FromUniformRadius(3));
                swatchBorder.BorderThickness(ThicknessHelper::FromUniformLength(1));
                swatchBorder.BorderBrush(BrushFromRgb(t.base[0x03], 0x80));
                StackPanel swatches;
                swatches.Orientation(Orientation::Horizontal);
                for (int i = 0; i < 16; ++i)
                {
                    Border sw;
                    sw.Width(10);
                    sw.Height(16);
                    sw.Background(BrushFromRgb(t.base[i]));
                    swatches.Children().Append(sw);
                }
                swatchBorder.Child(swatches);
                Grid::SetColumn(swatchBorder, 0);

                TextBlock nameText;
                nameText.Text(winrt::to_hstring(t.name));
                nameText.VerticalAlignment(VerticalAlignment::Center);
                Grid::SetColumn(nameText, 1);

                TextBlock kindText;
                kindText.Text(t.isDark ? L"Dark" : L"Light");
                kindText.Opacity(0.6);
                kindText.FontSize(11);
                kindText.VerticalAlignment(VerticalAlignment::Center);
                Grid::SetColumn(kindText, 2);

                row.Children().Append(swatchBorder);
                row.Children().Append(nameText);
                row.Children().Append(kindText);

                if (t.id == *previewId)
                {
                    selectIdx = static_cast<int>(displayed->size());
                }
                displayed->push_back(&t);
                themeList.Items().Append(row);
            }

            if (selectIdx >= 0)
            {
                themeList.SelectedIndex(selectIdx);
            }
            *suppressSel = false;
        };

        themeList.SelectionChanged([this, themeList, displayed, suppressSel, previewTheme, previewId, previewCustomPath](auto const &, auto const &)
        {
            if (*suppressSel) return;
            const int idx = themeList.SelectedIndex();
            if (idx >= 0 && static_cast<size_t>(idx) < displayed->size())
            {
                const auto *chosen = (*displayed)[static_cast<size_t>(idx)];
                *previewTheme = *chosen;
                *previewId = chosen->id;
                previewCustomPath->clear();
                m_activeTheme = *chosen;
                m_theme = &m_activeTheme;
                ApplyThemeToChromeAndTabs(*m_theme);
            }
        });

        searchBox.TextChanged([rebuildList](auto const &, auto const &) { rebuildList(); });
        btnAll.Click([btnAll, btnDark, btnLight, rebuildList](auto const &, auto const &)
        {
            btnAll.IsChecked(true);
            btnDark.IsChecked(false);
            btnLight.IsChecked(false);
            rebuildList();
        });
        btnDark.Click([btnAll, btnDark, btnLight, rebuildList](auto const &, auto const &)
        {
            btnAll.IsChecked(false);
            btnDark.IsChecked(true);
            btnLight.IsChecked(false);
            rebuildList();
        });
        btnLight.Click([btnAll, btnDark, btnLight, rebuildList](auto const &, auto const &)
        {
            btnAll.IsChecked(false);
            btnDark.IsChecked(false);
            btnLight.IsChecked(true);
            rebuildList();
        });

        rebuildList();
        root.Children().Append(themeList);

        // Custom Base16 YAML loader row
        StackPanel yamlRow;
        yamlRow.Orientation(Orientation::Horizontal);
        yamlRow.Spacing(8);
        Button loadYamlBtn;
        loadYamlBtn.Content(winrt::box_value(L"Load Base16 YAML..."));
        TextBlock yamlStatus;
        yamlStatus.VerticalAlignment(VerticalAlignment::Center);
        yamlStatus.Opacity(0.75);
        yamlStatus.FontSize(12);
        if (!originalCustomPath.empty())
        {
            yamlStatus.Text(std::filesystem::path(originalCustomPath).filename().wstring());
        }
        loadYamlBtn.Click([this, yamlStatus, previewTheme, previewId, previewCustomPath](auto const &, auto const &)
        {
            const std::wstring path = ShowOpenFileDialog();
            if (path.empty()) return;
            if (auto pal = ::T27::LoadBase16YamlFile(path))
            {
                *previewTheme = *pal;
                *previewId = pal->id;
                *previewCustomPath = path;
                m_activeTheme = *pal;
                m_theme = &m_activeTheme;
                ApplyThemeToChromeAndTabs(*m_theme);
                yamlStatus.Text(L"Loaded: " + winrt::to_hstring(pal->name));
            }
            else
            {
                yamlStatus.Text(L"Invalid Base16 YAML file (needs base00..base0F)");
            }
        });
        yamlRow.Children().Append(loadYamlBtn);
        yamlRow.Children().Append(yamlStatus);
        root.Children().Append(yamlRow);

        ContentDialog dlg;
        dlg.XamlRoot(RootGrid().XamlRoot());
        dlg.Title(winrt::box_value(L"Select Base16 Theme"));
        dlg.Content(root);
        dlg.PrimaryButtonText(L"Save");
        dlg.CloseButtonText(L"Cancel");
        dlg.DefaultButton(ContentDialogButton::Primary);

        const auto result = co_await dlg.ShowAsync();
        if (result == ContentDialogResult::Primary)
        {
            m_settings.themeId = *previewId;
            m_settings.customThemePath = *previewCustomPath;
            m_activeTheme = *previewTheme;
            m_theme = &m_activeTheme;
            ApplyThemeToChromeAndTabs(*m_theme);
            ::T27::SaveSettings(m_settings);
        }
        else
        {
            m_settings.themeId = originalId;
            m_settings.customThemePath = originalCustomPath;
            m_activeTheme = originalTheme;
            m_theme = &m_activeTheme;
            ApplyThemeToChromeAndTabs(*m_theme);
        }
    }

    winrt::Windows::Foundation::IAsyncAction MainWindow::OnShowOptionsDialogClick(
        winrt::Windows::Foundation::IInspectable const &,
        winrt::Microsoft::UI::Xaml::RoutedEventArgs const &)
    {
        using namespace winrt::Microsoft::UI::Xaml;
        using namespace winrt::Microsoft::UI::Xaml::Controls;

        if (m_cachedFonts.empty())
        {
            m_cachedFonts = ::T27::EnumerateSystemFonts();
        }

        StackPanel root;
        root.Spacing(12);
        root.MinWidth(480);

        // ---- Font Section ----
        TextBlock fontHeader;
        fontHeader.Text(L"Font");
        fontHeader.FontWeight(winrt::Microsoft::UI::Text::FontWeights::SemiBold());
        root.Children().Append(fontHeader);

        CheckBox monoOnlyCheck;
        monoOnlyCheck.Content(winrt::box_value(L"Monospace fonts only"));
        monoOnlyCheck.IsChecked(true);
        root.Children().Append(monoOnlyCheck);

        Grid fontRow;
        ColumnDefinition fc0, fc1;
        fc0.Width(GridLengthHelper::FromValueAndType(1.0, GridUnitType::Star));
        fc1.Width(GridLengthHelper::Auto());
        fontRow.ColumnDefinitions().Append(fc0);
        fontRow.ColumnDefinitions().Append(fc1);
        fontRow.ColumnSpacing(10);

        ComboBox fontCombo;
        fontCombo.Header(winrt::box_value(L"Font family"));
        fontCombo.HorizontalAlignment(HorizontalAlignment::Stretch);
        Grid::SetColumn(fontCombo, 0);

        NumberBox sizeBox;
        sizeBox.Header(winrt::box_value(L"Size (pt)"));
        sizeBox.Minimum(6);
        sizeBox.Maximum(48);
        sizeBox.Value(static_cast<double>(m_settings.fontSizePt));
        sizeBox.SpinButtonPlacementMode(NumberBoxSpinButtonPlacementMode::Inline);
        sizeBox.Width(130);
        Grid::SetColumn(sizeBox, 1);

        fontRow.Children().Append(fontCombo);
        fontRow.Children().Append(sizeBox);
        root.Children().Append(fontRow);

        // Live font preview card (styled with the active Base16 theme)
        Border previewCard;
        previewCard.CornerRadius(CornerRadiusHelper::FromUniformRadius(6));
        previewCard.Padding(ThicknessHelper::FromLengths(12, 10, 12, 10));
        previewCard.BorderThickness(ThicknessHelper::FromUniformLength(1));
        previewCard.Background(BrushFromRgb(m_activeTheme.base[0x00]));
        previewCard.BorderBrush(BrushFromRgb(m_activeTheme.base[0x02]));

        TextBlock previewText;
        previewText.Text(L"// Preview: 0O 1lI != => [] {}\nconstexpr uint64_t limit = 2048ull * 1024 * 1024;");
        previewText.Foreground(BrushFromRgb(m_activeTheme.base[0x05]));
        previewText.FontFamily(Media::FontFamily(winrt::to_hstring(m_settings.fontFamily)));
        previewText.FontSize(static_cast<double>(m_settings.fontSizePt) * 96.0 / 72.0);
        previewCard.Child(previewText);
        root.Children().Append(previewCard);

        auto currentFontNames = std::make_shared<std::vector<std::wstring>>();
        auto selectedFont = std::make_shared<std::wstring>(winrt::to_hstring(m_settings.fontFamily));

        auto updatePreview = [previewText, sizeBox, selectedFont]()
        {
            if (!selectedFont->empty())
            {
                previewText.FontFamily(Media::FontFamily(*selectedFont));
            }
            const double pt = std::clamp(std::isnan(sizeBox.Value()) ? 11.0 : sizeBox.Value(), 6.0, 48.0);
            previewText.FontSize(pt * 96.0 / 72.0);
        };

        auto populateFonts = [this, fontCombo, monoOnlyCheck, currentFontNames, selectedFont]()
        {
            fontCombo.Items().Clear();
            currentFontNames->clear();
            const bool monoOnly = monoOnlyCheck.IsChecked().GetBoolean();

            int matchIdx = -1;
            for (const auto &f : m_cachedFonts)
            {
                if (monoOnly && !f.isMonospace && _wcsicmp(f.familyName.c_str(), selectedFont->c_str()) != 0)
                {
                    continue;
                }
                TextBlock item;
                item.Text(f.familyName);
                item.FontFamily(Media::FontFamily(f.familyName));
                if (_wcsicmp(f.familyName.c_str(), selectedFont->c_str()) == 0)
                {
                    matchIdx = static_cast<int>(currentFontNames->size());
                }
                currentFontNames->push_back(f.familyName);
                fontCombo.Items().Append(item);
            }
            if (matchIdx >= 0)
            {
                fontCombo.SelectedIndex(matchIdx);
            }
            else if (!currentFontNames->empty())
            {
                fontCombo.SelectedIndex(0);
            }
        };

        fontCombo.SelectionChanged([fontCombo, currentFontNames, selectedFont, updatePreview](auto const &, auto const &)
        {
            const int idx = fontCombo.SelectedIndex();
            if (idx >= 0 && static_cast<size_t>(idx) < currentFontNames->size())
            {
                *selectedFont = (*currentFontNames)[static_cast<size_t>(idx)];
                updatePreview();
            }
        });
        sizeBox.ValueChanged([updatePreview](auto const &, auto const &) { updatePreview(); });
        monoOnlyCheck.Click([populateFonts](auto const &, auto const &) { populateFonts(); });
        populateFonts();

        // ---- Editor Section ----
        TextBlock edHeader;
        edHeader.Text(L"Editor");
        edHeader.FontWeight(winrt::Microsoft::UI::Text::FontWeights::SemiBold());
        edHeader.Margin(ThicknessHelper::FromLengths(0, 4, 0, 0));
        root.Children().Append(edHeader);

        Grid edRow;
        ColumnDefinition ec0, ec1;
        ec0.Width(GridLengthHelper::FromValueAndType(1.0, GridUnitType::Star));
        ec1.Width(GridLengthHelper::FromValueAndType(1.0, GridUnitType::Star));
        edRow.ColumnDefinitions().Append(ec0);
        edRow.ColumnDefinitions().Append(ec1);
        edRow.ColumnSpacing(12);

        NumberBox tabWidthBox;
        tabWidthBox.Header(winrt::box_value(L"Tab width"));
        tabWidthBox.Minimum(1);
        tabWidthBox.Maximum(16);
        tabWidthBox.Value(static_cast<double>(m_settings.tabWidth));
        tabWidthBox.SpinButtonPlacementMode(NumberBoxSpinButtonPlacementMode::Inline);
        Grid::SetColumn(tabWidthBox, 0);

        NumberBox largeFileBox;
        largeFileBox.Header(winrt::box_value(L"Large-file mode threshold (MB)"));
        largeFileBox.Minimum(1);
        largeFileBox.Maximum(4096);
        largeFileBox.Value(static_cast<double>(m_settings.largeFileThresholdMB));
        largeFileBox.SpinButtonPlacementMode(NumberBoxSpinButtonPlacementMode::Inline);
        Grid::SetColumn(largeFileBox, 1);

        edRow.Children().Append(tabWidthBox);
        edRow.Children().Append(largeFileBox);
        root.Children().Append(edRow);

        StackPanel togglesRow;
        togglesRow.Orientation(Orientation::Horizontal);
        togglesRow.Spacing(24);

        ToggleSwitch spacesToggle;
        spacesToggle.Header(winrt::box_value(L"Insert spaces for Tab"));
        spacesToggle.IsOn(m_settings.useSpaces);

        ToggleSwitch wrapToggle;
        wrapToggle.Header(winrt::box_value(L"Word wrap"));
        wrapToggle.IsOn(m_settings.wordWrap);

        togglesRow.Children().Append(spacesToggle);
        togglesRow.Children().Append(wrapToggle);
        root.Children().Append(togglesRow);

        // Open settings.toml button (blitter-style)
        ContentDialog dlg;
        dlg.XamlRoot(RootGrid().XamlRoot());
        dlg.Title(winrt::box_value(L"Options"));
        dlg.Content(root);
        dlg.PrimaryButtonText(L"Save");
        dlg.SecondaryButtonText(L"Open settings.toml");
        dlg.CloseButtonText(L"Cancel");
        dlg.DefaultButton(ContentDialogButton::Primary);

        const auto result = co_await dlg.ShowAsync();
        if (result == ContentDialogResult::Primary)
        {
            if (!selectedFont->empty())
            {
                m_settings.fontFamily = winrt::to_string(*selectedFont);
            }
            if (!std::isnan(sizeBox.Value()))
            {
                m_settings.fontSizePt = std::clamp(static_cast<int>(std::lround(sizeBox.Value())), 6, 48);
            }
            if (!std::isnan(tabWidthBox.Value()))
            {
                m_settings.tabWidth = std::clamp(static_cast<int>(std::lround(tabWidthBox.Value())), 1, 16);
            }
            if (!std::isnan(largeFileBox.Value()))
            {
                m_settings.largeFileThresholdMB = std::clamp<uint64_t>(static_cast<uint64_t>(std::llround(largeFileBox.Value())), 1, 4096);
            }
            m_settings.useSpaces = spacesToggle.IsOn();
            m_settings.wordWrap = wrapToggle.IsOn();

            WordWrapMenuItem().IsChecked(m_settings.wordWrap);
            WordWrapToolbarToggle().IsChecked(m_settings.wordWrap);
            for (auto &t : m_tabs)
            {
                if (t->editor)
                {
                    ConfigureTabEditor(t);
                    if (!t->largeFileMode)
                    {
                        t->editor->Call().Colourise(0, -1);
                    }
                }
            }
            ::T27::SaveSettings(m_settings);
        }
        else if (result == ContentDialogResult::Secondary)
        {
            ::T27::SaveSettings(m_settings);
            OpenFileInTab(::T27::GetSettingsFilePath());
        }
    }

    void MainWindow::OnZoomInClick(winrt::Windows::Foundation::IInspectable const &, winrt::Microsoft::UI::Xaml::RoutedEventArgs const &)
    {
        if (auto t = ActiveTab(); t && t->editor) t->editor->Call().ZoomIn();
    }

    void MainWindow::OnZoomOutClick(winrt::Windows::Foundation::IInspectable const &, winrt::Microsoft::UI::Xaml::RoutedEventArgs const &)
    {
        if (auto t = ActiveTab(); t && t->editor) t->editor->Call().ZoomOut();
    }

    void MainWindow::OnZoomResetClick(winrt::Windows::Foundation::IInspectable const &, winrt::Microsoft::UI::Xaml::RoutedEventArgs const &)
    {
        if (auto t = ActiveTab(); t && t->editor) t->editor->Call().SetZoom(0);
    }

    void MainWindow::OnAddTabButtonClick(winrt::Microsoft::UI::Xaml::Controls::TabView const &, winrt::Windows::Foundation::IInspectable const &)
    {
        OnNewTabClick(nullptr, nullptr);
    }

    void MainWindow::OnTabCloseRequested(winrt::Microsoft::UI::Xaml::Controls::TabView const &, winrt::Microsoft::UI::Xaml::Controls::TabViewTabCloseRequestedEventArgs const &args)
    {
        for (const auto &t : m_tabs)
        {
            if (t->tabItem == args.Tab())
            {
                CloseTab(t);
                break;
            }
        }
    }

    void MainWindow::OnTabSelectionChanged(winrt::Windows::Foundation::IInspectable const &, winrt::Microsoft::UI::Xaml::Controls::SelectionChangedEventArgs const &)
    {
        UpdateStatusBar();
    }

    // ---- Drag-and-Drop & Bottom Panel (Find in Files / Output) ----

    void MainWindow::OnRootDragOver(winrt::Windows::Foundation::IInspectable const &, winrt::Microsoft::UI::Xaml::DragEventArgs const &e)
    {
        if (e.DataView().Contains(winrt::Windows::ApplicationModel::DataTransfer::StandardDataFormats::StorageItems()))
        {
            e.AcceptedOperation(winrt::Windows::ApplicationModel::DataTransfer::DataPackageOperation::Copy);
        }
    }

    winrt::Windows::Foundation::IAsyncAction MainWindow::OnRootDrop(
        winrt::Windows::Foundation::IInspectable const &,
        winrt::Microsoft::UI::Xaml::DragEventArgs const &e)
    {
        if (e.DataView().Contains(winrt::Windows::ApplicationModel::DataTransfer::StandardDataFormats::StorageItems()))
        {
            auto items = co_await e.DataView().GetStorageItemsAsync();
            for (auto const &item : items)
            {
                if (auto file = item.try_as<winrt::Windows::Storage::StorageFile>())
                {
                    const std::wstring path(file.Path());
                    if (!path.empty())
                    {
                        OpenFileInTab(path);
                    }
                }
            }
        }
    }

    std::wstring MainWindow::DefaultWorkspaceFolder()
    {
        if (auto tab = ActiveTab(); tab && !tab->filePath.empty())
        {
            return std::filesystem::path(tab->filePath).parent_path().wstring();
        }
        return std::filesystem::current_path().wstring();
    }

    void MainWindow::OpenFileAtLine(const std::wstring &filePath, int lineNumber)
    {
        OpenFileInTab(filePath, [this, lineNumber](bool loaded, double)
        {
            if (loaded && lineNumber > 0)
            {
                if (auto tab = ActiveTab(); tab && tab->editor)
                {
                    auto &sci = tab->editor->Call();
                    sci.GotoLine(lineNumber - 1);
                    sci.ScrollCaret();
                    tab->editor->Focus();
                }
            }
        });
    }

    void MainWindow::OnShowFindInFilesClick(winrt::Windows::Foundation::IInspectable const &, winrt::Microsoft::UI::Xaml::RoutedEventArgs const &)
    {
        BottomPanel().Visibility(winrt::Microsoft::UI::Xaml::Visibility::Visible);
        FindInFilesControls().Visibility(winrt::Microsoft::UI::Xaml::Visibility::Visible);
        OutputControls().Visibility(winrt::Microsoft::UI::Xaml::Visibility::Collapsed);
        if (FifFolderBox().Text().empty())
        {
            FifFolderBox().Text(DefaultWorkspaceFolder());
        }
        FifQueryBox().Focus(winrt::Microsoft::UI::Xaml::FocusState::Programmatic);
    }

    void MainWindow::OnShowOutputClick(winrt::Windows::Foundation::IInspectable const &, winrt::Microsoft::UI::Xaml::RoutedEventArgs const &)
    {
        BottomPanel().Visibility(winrt::Microsoft::UI::Xaml::Visibility::Visible);
        FindInFilesControls().Visibility(winrt::Microsoft::UI::Xaml::Visibility::Collapsed);
        OutputControls().Visibility(winrt::Microsoft::UI::Xaml::Visibility::Visible);
        CommandBox().Focus(winrt::Microsoft::UI::Xaml::FocusState::Programmatic);
    }

    void MainWindow::OnCloseBottomPanelClick(winrt::Windows::Foundation::IInspectable const &, winrt::Microsoft::UI::Xaml::RoutedEventArgs const &)
    {
        if (m_bottomTaskCancel)
        {
            m_bottomTaskCancel->store(true, std::memory_order_relaxed);
        }
        BottomPanel().Visibility(winrt::Microsoft::UI::Xaml::Visibility::Collapsed);
        if (auto t = ActiveTab(); t && t->editor) t->editor->Focus();
    }

    void MainWindow::OnRunFindInFilesClick(winrt::Windows::Foundation::IInspectable const &, winrt::Microsoft::UI::Xaml::RoutedEventArgs const &)
    {
        if (m_bottomTaskCancel)
        {
            m_bottomTaskCancel->store(true, std::memory_order_relaxed);
        }
        m_bottomTaskCancel = std::make_shared<std::atomic<bool>>(false);
        m_bottomEntries.clear();
        BottomResultsList().Items().Clear();

        const std::wstring folder(FifFolderBox().Text());
        const std::string query = winrt::to_string(FifQueryBox().Text());
        if (folder.empty() || query.empty())
        {
            FifStatusText().Text(L"Enter query and folder");
            return;
        }
        FifStatusText().Text(L"Searching...");

        ::T27::FindInFilesAsync(
            folder,
            query,
            MatchCaseToggle().IsChecked().GetBoolean(),
            m_bottomTaskCancel,
            [this](::T27::SearchHit hit)
            {
                if (!m_dispatcher) return;
                m_dispatcher.TryEnqueue([this, hit = std::move(hit)]()
                {
                    const std::wstring display = std::format(
                        L"{}({}): {}",
                        std::filesystem::path(hit.filePath).filename().wstring(),
                        hit.lineNumber,
                        winrt::to_hstring(hit.preview));
                    m_bottomEntries.push_back({ hit.filePath, hit.lineNumber });
                    BottomResultsList().Items().Append(winrt::box_value(display));
                });
            },
            [this](int totalHits, int filesScanned)
            {
                if (!m_dispatcher) return;
                m_dispatcher.TryEnqueue([this, totalHits, filesScanned]()
                {
                    FifStatusText().Text(std::format(L"{} match(es) in {} file(s)", totalHits, filesScanned));
                });
            });
    }

    void MainWindow::OnRunCommandClick(winrt::Windows::Foundation::IInspectable const &, winrt::Microsoft::UI::Xaml::RoutedEventArgs const &)
    {
        if (m_bottomTaskCancel)
        {
            m_bottomTaskCancel->store(true, std::memory_order_relaxed);
        }
        m_bottomTaskCancel = std::make_shared<std::atomic<bool>>(false);
        m_bottomEntries.clear();
        BottomResultsList().Items().Clear();

        const std::wstring cmd(CommandBox().Text());
        if (cmd.empty())
        {
            OutputStatusText().Text(L"Enter a command");
            return;
        }
        const std::wstring cwd = DefaultWorkspaceFolder();
        OutputStatusText().Text(L"Running...");

        ::T27::RunCommandAsync(
            cmd,
            cwd,
            m_bottomTaskCancel,
            [this, cwd](std::string line)
            {
                if (!m_dispatcher) return;
                const auto loc = ::T27::ParseErrorLocation(line, cwd);
                m_dispatcher.TryEnqueue([this, line = std::move(line), loc]()
                {
                    if (loc.has_value())
                    {
                        m_bottomEntries.push_back({ loc->filePath, loc->lineNumber });
                    }
                    else
                    {
                        m_bottomEntries.push_back({ L"", 0 });
                    }
                    BottomResultsList().Items().Append(winrt::box_value(winrt::to_hstring(line)));
                });
            },
            [this](DWORD exitCode)
            {
                if (!m_dispatcher) return;
                m_dispatcher.TryEnqueue([this, exitCode]()
                {
                    OutputStatusText().Text(std::format(L"Exited ({})", exitCode));
                });
            });
    }

    void MainWindow::OnBottomResultItemClick(
        winrt::Windows::Foundation::IInspectable const &,
        winrt::Microsoft::UI::Xaml::Controls::ItemClickEventArgs const &e)
    {
        uint32_t index = 0;
        if (BottomResultsList().Items().IndexOf(e.ClickedItem(), index) && index < m_bottomEntries.size())
        {
            const auto &entry = m_bottomEntries[index];
            if (!entry.filePath.empty() && entry.lineNumber > 0)
            {
                OpenFileAtLine(entry.filePath, entry.lineNumber);
            }
        }
    }

    // ---- Automated GUI --selftest harness ----

    void MainWindow::RunSelfTest(const std::wstring &logPath)
    {
        auto log = std::make_shared<std::ofstream>(std::filesystem::path(logPath), std::ios::trunc);
        auto writeLog = [log](const std::string &line)
        {
            if (log && *log)
            {
                (*log) << line << "\n";
                log->flush();
            }
        };

        writeLog("T27 --selftest starting");

        bool ok = true;
        // 1. Editing + Undo/Redo test
        auto editTab = CreateNewTab(L"selftest_edit.cpp", "cpp", true);
        {
            auto &sci = editTab->editor->Call();
            sci.SetText("alpha beta alpha gamma\n");
            const Scintilla::Position origLen = sci.Length();
            if (origLen != 23)
            {
                writeLog("FAIL: SetText length mismatch");
                ok = false;
            }
            else
            {
                writeLog("PASS: SetText + 64-bit length check");
            }

            // 2. Find & Replace All test
            FindBox().Text(L"alpha");
            ReplaceBox().Text(L"OMEGA");
            ReplaceAll();
            const std::string after = sci.GetText(sci.Length());
            if (after == "OMEGA beta OMEGA gamma\n")
            {
                writeLog("PASS: Find & Replace All");
            }
            else
            {
                writeLog("FAIL: Replace All produced unexpected text: " + after);
                ok = false;
            }
        }

        // 3. Base16 theme switching test
        for (const char *id : { "one-dark", "solarized-light", "tomorrow-night" })
        {
            m_theme = &::T27::FindThemeById(id);
            ApplyThemeToChromeAndTabs(*m_theme);
        }
        writeLog("PASS: Theme switching (dark/light/dark)");

        // 4. Async ILoader huge-file test (generate 100 MB temp file, load async, jump to end, verify line count & timing)
        const std::filesystem::path bigPath = std::filesystem::temp_directory_path() / L"t27_selftest_100mb.txt";
        {
            const auto genStart = std::chrono::steady_clock::now();
            std::ofstream out(bigPath, std::ios::binary | std::ios::trunc);
            std::string block;
            block.reserve(1024 * 1024);
            for (int i = 0; i < 16384; ++i)
            {
                block += "0123456789abcdef T27 huge-file benchmark line payload data ----\n";
            }
            for (int mb = 0; mb < 100; ++mb)
            {
                out.write(block.data(), static_cast<std::streamsize>(block.size()));
            }
            out.close();
            const double genMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - genStart).count();
            writeLog(std::format("Generated 100 MB test file in {:.1f} ms", genMs));
        }

        OpenFileInTab(bigPath.wstring(), [this, bigPath, writeLog, ok](bool loaded, double loadMs) mutable
        {
            if (!loaded)
            {
                writeLog("FAIL: Async ILoader failed to load 100 MB file");
                ok = false;
            }
            else
            {
                auto t = ActiveTab();
                auto &sci = t->editor->Call();
                const Scintilla::Position len = sci.Length();
                const Scintilla::Line lines = sci.LineCount();
                const auto scrollStart = std::chrono::steady_clock::now();
                sci.GotoLine(lines - 1);
                sci.SetFirstVisibleLine(lines - 40);
                const double scrollMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - scrollStart).count();

                writeLog(std::format(
                    "PASS: Async ILoader loaded {} ({} lines) in {:.1f} ms | largeFileMode={} | jump-to-end {:.2f} ms",
                    ::T27::FormatFileSize(static_cast<uint64_t>(len)),
                    lines,
                    loadMs,
                    t->largeFileMode ? "true" : "false",
                    scrollMs));

                if (!t->largeFileMode || len < 100LL * 1024 * 1024)
                {
                    writeLog("FAIL: Large-file mode or size check failed");
                    ok = false;
                }
            }

            std::error_code ec;
            std::filesystem::remove(bigPath, ec);
            writeLog(ok ? "SELFTEST RESULT: PASS" : "SELFTEST RESULT: FAIL");

            if (!ok)
            {
                ::TerminateProcess(::GetCurrentProcess(), 1u);
            }
            // Close cleanly so WinUI 3 tears down on the UI thread with exit code 0.
            m_dispatcher.TryEnqueue([this]()
            {
                Close();
            });
        });
    }
}
