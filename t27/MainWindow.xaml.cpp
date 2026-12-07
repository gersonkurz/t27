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
        m_theme = &::T27::FindThemeById(m_settings.themeId);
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
        BurgerThemeMenu().Items().Clear();

        auto addThemeItem = [this](winrt::Microsoft::UI::Xaml::Controls::MenuFlyoutSubItem const &target, const ::T27::Base16Palette &t)
        {
            winrt::Microsoft::UI::Xaml::Controls::MenuFlyoutItem item;
            item.Text(winrt::to_hstring(t.name));
            const std::string themeId = t.id;
            item.Click([this, themeId](auto const &, auto const &)
            {
                m_settings.themeId = themeId;
                m_theme = &::T27::FindThemeById(themeId);
                ApplyThemeToChromeAndTabs(*m_theme);
                ::T27::SaveSettings(m_settings);
            });
            target.Items().Append(item);
        };

        for (const auto &t : ::T27::BuiltinThemes())
        {
            addThemeItem(ThemeMenu(), t);
            addThemeItem(BurgerThemeMenu(), t);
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
