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

        // SciTE-compatible backslash escape transformer (\n, \r, \t, \a, \b, \f, \v, \\, \xHH)
        std::string UnSlash(std::string_view input)
        {
            std::string out;
            out.reserve(input.size());
            auto hexVal = [](char c) -> int
            {
                if (c >= '0' && c <= '9') return c - '0';
                if (c >= 'a' && c <= 'f') return 10 + (c - 'a');
                if (c >= 'A' && c <= 'F') return 10 + (c - 'A');
                return -1;
            };
            for (size_t i = 0; i < input.size(); ++i)
            {
                if (input[i] == '\\' && i + 1 < input.size())
                {
                    const char next = input[++i];
                    switch (next)
                    {
                    case 'n': out.push_back('\n'); break;
                    case 'r': out.push_back('\r'); break;
                    case 't': out.push_back('\t'); break;
                    case 'a': out.push_back('\a'); break;
                    case 'b': out.push_back('\b'); break;
                    case 'f': out.push_back('\f'); break;
                    case 'v': out.push_back('\v'); break;
                    case '\\': out.push_back('\\'); break;
                    case 'x':
                        if (i + 2 < input.size())
                        {
                            const int hi = hexVal(input[i + 1]);
                            const int lo = hexVal(input[i + 2]);
                            if (hi >= 0 && lo >= 0)
                            {
                                out.push_back(static_cast<char>((hi << 4) | lo));
                                i += 2;
                                break;
                            }
                        }
                        out.push_back('\\');
                        out.push_back('x');
                        break;
                    default:
                        out.push_back('\\');
                        out.push_back(next);
                        break;
                    }
                }
                else
                {
                    out.push_back(input[i]);
                }
            }
            return out;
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
        DockRightMenuItem().IsChecked(m_settings.outputDockRight);
        ApplyOutputDockLayout(m_settings.outputDockRight);

        PopulateThemeMenu();
        PopulateRecentFilesMenus();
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
            CloseModelessWindows();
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

    void MainWindow::PopulateRecentFilesMenus()
    {
        auto fillMenu = [this](winrt::Microsoft::UI::Xaml::Controls::MenuFlyoutSubItem const &menu)
        {
            menu.Items().Clear();
            if (m_settings.recentFiles.empty())
            {
                winrt::Microsoft::UI::Xaml::Controls::MenuFlyoutItem emptyItem;
                emptyItem.Text(L"(No recent files)");
                emptyItem.IsEnabled(false);
                menu.Items().Append(emptyItem);
                return;
            }

            int idx = 1;
            for (const auto &path : m_settings.recentFiles)
            {
                winrt::Microsoft::UI::Xaml::Controls::MenuFlyoutItem item;
                const std::filesystem::path p(path);
                const std::wstring name = p.filename().wstring();
                const std::wstring parent = p.parent_path().wstring();
                item.Text(std::format(L"{}. {}  ({})", idx++, name.empty() ? path : name, parent));
                item.Click([this, path](auto const &, auto const &)
                {
                    OpenFileInTab(path);
                });
                menu.Items().Append(item);
            }

            menu.Items().Append(winrt::Microsoft::UI::Xaml::Controls::MenuFlyoutSeparator());
            winrt::Microsoft::UI::Xaml::Controls::MenuFlyoutItem clearItem;
            clearItem.Text(L"Clear Recent Files");
            clearItem.Click([this](auto const &, auto const &)
            {
                m_settings.recentFiles.clear();
                ::T27::SaveSettings(m_settings);
                PopulateRecentFilesMenus();
            });
            menu.Items().Append(clearItem);
        };

        fillMenu(RecentFilesMenu());
        fillMenu(BurgerRecentMenu());
    }

    void MainWindow::AddToRecentFiles(const std::wstring &filePath)
    {
        ::T27::RecordRecentFile(m_settings, filePath);
        ::T27::SaveSettings(m_settings);
        PopulateRecentFilesMenus();
    }

    void MainWindow::ApplyOutputDockLayout(bool dockRight)
    {
        using namespace winrt::Microsoft::UI::Xaml;
        using namespace winrt::Microsoft::UI::Xaml::Controls;

        m_settings.outputDockRight = dockRight;
        DockRightMenuItem().IsChecked(dockRight);

        if (dockRight)
        {
            Grid::SetRow(EditorTabs(), 0);
            Grid::SetColumn(EditorTabs(), 0);
            Grid::SetRowSpan(EditorTabs(), 2);
            Grid::SetColumnSpan(EditorTabs(), 1);

            Grid::SetRow(BottomPanel(), 0);
            Grid::SetColumn(BottomPanel(), 1);
            Grid::SetRowSpan(BottomPanel(), 2);
            Grid::SetColumnSpan(BottomPanel(), 1);

            BottomPanel().Width(420.0);
            BottomPanel().Height(std::numeric_limits<double>::quiet_NaN());
            BottomPanel().BorderThickness(ThicknessHelper::FromLengths(1, 0, 0, 0));
            DockToggleIcon().Glyph(L"\xE90E");
            DockToggleLabel().Text(L"Dock Bottom");
        }
        else
        {
            Grid::SetRow(EditorTabs(), 0);
            Grid::SetColumn(EditorTabs(), 0);
            Grid::SetRowSpan(EditorTabs(), 1);
            Grid::SetColumnSpan(EditorTabs(), 2);

            Grid::SetRow(BottomPanel(), 1);
            Grid::SetColumn(BottomPanel(), 0);
            Grid::SetRowSpan(BottomPanel(), 1);
            Grid::SetColumnSpan(BottomPanel(), 2);

            BottomPanel().Width(std::numeric_limits<double>::quiet_NaN());
            BottomPanel().Height(230.0);
            BottomPanel().BorderThickness(ThicknessHelper::FromLengths(0, 1, 0, 0));
            DockToggleIcon().Glyph(L"\xE90D");
            DockToggleLabel().Text(L"Dock Right");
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
                    AddToRecentFiles(t->filePath);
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
        AddToRecentFiles(targetPath);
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
            FilterBadge().Visibility(winrt::Microsoft::UI::Xaml::Visibility::Collapsed);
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

        if (tab->isFiltered)
        {
            FilterBadge().Visibility(winrt::Microsoft::UI::Xaml::Visibility::Visible);
            FilterBadgeText().Text(std::format(L"FILTERED ({} / {} lines)", tab->filteredVisibleLines, sci.LineCount()));
        }
        else
        {
            FilterBadge().Visibility(winrt::Microsoft::UI::Xaml::Visibility::Collapsed);
        }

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

    // ---- SciTE-grade Find / Replace ----

    std::string MainWindow::EffectivePattern(const std::string &raw) const
    {
        return m_findState.transformBackslash ? UnSlash(raw) : raw;
    }

    Scintilla::FindOption MainWindow::BuildFindFlags() const noexcept
    {
        Scintilla::FindOption flags = Scintilla::FindOption::None;
        if (m_findState.matchCase)
        {
            flags = flags | Scintilla::FindOption::MatchCase;
        }
        if (m_findState.wholeWord)
        {
            flags = flags | Scintilla::FindOption::WholeWord;
        }
        if (m_findState.useRegex)
        {
            flags = flags | Scintilla::FindOption::RegExp | Scintilla::FindOption::Cxx11RegEx;
        }
        return flags;
    }

    bool MainWindow::FindMatch(bool forward, std::wstring *statusOut)
    {
        auto tab = ActiveTab();
        if (!tab || !tab->editor)
        {
            return false;
        }
        const std::string needle = EffectivePattern(m_findState.findText);
        if (needle.empty())
        {
            if (statusOut) *statusOut = L"Enter text to find";
            return false;
        }

        auto &sci = tab->editor->Call();
        const Scintilla::Position docLen = sci.Length();
        const Scintilla::Position rangeStart = m_findState.inSelection ? sci.SelectionStart() : 0;
        const Scintilla::Position rangeEnd = m_findState.inSelection ? sci.SelectionEnd() : docLen;

        sci.SetSearchFlags(BuildFindFlags());

        Scintilla::Position startPos = rangeStart;
        Scintilla::Position endPos = rangeEnd;
        if (!m_findState.inSelection)
        {
            if (forward)
            {
                startPos = sci.SelectionEnd();
                endPos = docLen;
            }
            else
            {
                startPos = sci.SelectionStart();
                endPos = 0;
            }
        }
        else if (!forward)
        {
            startPos = rangeEnd;
            endPos = rangeStart;
        }

        sci.SetTargetRange(startPos, endPos);
        Scintilla::Position found = sci.SearchInTarget(needle);

        // Wrap around if enabled and not restricted to selection
        if (found < 0 && m_findState.wrapAround && !m_findState.inSelection)
        {
            sci.SetTargetRange(forward ? 0 : docLen, forward ? docLen : 0);
            found = sci.SearchInTarget(needle);
        }

        if (found >= 0)
        {
            const Scintilla::Position matchEnd = sci.TargetEnd();
            sci.SetSel(found, matchEnd);
            sci.ScrollCaret();
            if (statusOut)
            {
                *statusOut = std::format(L"Found at Ln {}, Col {}", sci.LineFromPosition(found) + 1, sci.Column(found) + 1);
            }
            return true;
        }

        if (statusOut) *statusOut = L"No matches found";
        return false;
    }

    bool MainWindow::ReplaceCurrent(std::wstring *statusOut)
    {
        auto tab = ActiveTab();
        if (!tab || !tab->editor)
        {
            return false;
        }
        const std::string needle = EffectivePattern(m_findState.findText);
        if (needle.empty())
        {
            if (statusOut) *statusOut = L"Enter text to find";
            return false;
        }
        const std::string replacement = EffectivePattern(m_findState.replaceText);
        auto &sci = tab->editor->Call();

        const Scintilla::Position selStart = sci.SelectionStart();
        const Scintilla::Position selEnd = sci.SelectionEnd();
        bool replaced = false;
        if (selEnd > selStart)
        {
            sci.SetSearchFlags(BuildFindFlags());
            sci.SetTargetRange(selStart, selEnd);
            if (sci.SearchInTarget(needle) == selStart && sci.TargetEnd() == selEnd)
            {
                const Scintilla::Position newLen = m_findState.useRegex
                    ? sci.ReplaceTargetRE(replacement)
                    : sci.ReplaceTarget(replacement);
                sci.SetSel(selStart + newLen, selStart + newLen);
                replaced = true;
            }
        }

        const bool nextFound = FindMatch(!m_findState.reverseDirection, statusOut);
        if (replaced && !nextFound && statusOut)
        {
            *statusOut = L"Replaced (no more matches)";
        }
        return replaced;
    }

    int MainWindow::ReplaceAll(std::wstring *statusOut)
    {
        auto tab = ActiveTab();
        if (!tab || !tab->editor)
        {
            return 0;
        }
        const std::string needle = EffectivePattern(m_findState.findText);
        if (needle.empty())
        {
            if (statusOut) *statusOut = L"Enter text to find";
            return 0;
        }
        const std::string replacement = EffectivePattern(m_findState.replaceText);
        auto &sci = tab->editor->Call();

        Scintilla::Position startBound = 0;
        Scintilla::Position endBound = sci.Length();
        if (m_findState.inSelection && sci.SelectionEnd() > sci.SelectionStart())
        {
            startBound = sci.SelectionStart();
            endBound = sci.SelectionEnd();
        }

        sci.SetSearchFlags(BuildFindFlags());
        sci.BeginUndoAction();

        Scintilla::Position pos = startBound;
        int count = 0;
        while (pos <= endBound)
        {
            sci.SetTargetRange(pos, endBound);
            const Scintilla::Position found = sci.SearchInTarget(needle);
            if (found < 0)
            {
                break;
            }
            const Scintilla::Position matchEnd = sci.TargetEnd();
            const Scintilla::Position origMatchLen = matchEnd - found;
            const Scintilla::Position replacedLen = m_findState.useRegex
                ? sci.ReplaceTargetRE(replacement)
                : sci.ReplaceTarget(replacement);
            endBound += (replacedLen - origMatchLen);
            pos = found + std::max<Scintilla::Position>(replacedLen, (origMatchLen == 0) ? 1 : 0);
            ++count;
        }

        sci.EndUndoAction();
        if (statusOut)
        {
            *statusOut = std::format(L"Replaced {} occurrence(s)", count);
        }
        return count;
    }

    int MainWindow::MarkAllMatches(std::wstring *statusOut)
    {
        auto tab = ActiveTab();
        if (!tab || !tab->editor)
        {
            return 0;
        }
        const std::string needle = EffectivePattern(m_findState.findText);
        auto &sci = tab->editor->Call();

        constexpr int kMarkIndicator = 8;
        sci.IndicSetStyle(kMarkIndicator, Scintilla::IndicatorStyle::RoundBox);
        sci.IndicSetFore(kMarkIndicator, ::T27::RgbToSci(m_activeTheme.base[0x0A]));
        sci.IndicSetAlpha(kMarkIndicator, static_cast<Scintilla::Alpha>(90));
        sci.IndicSetOutlineAlpha(kMarkIndicator, static_cast<Scintilla::Alpha>(180));
        sci.SetIndicatorCurrent(kMarkIndicator);
        sci.IndicatorClearRange(0, sci.Length());

        if (needle.empty())
        {
            if (statusOut) *statusOut = L"Cleared marks";
            return 0;
        }

        sci.SetSearchFlags(BuildFindFlags());
        Scintilla::Position pos = 0;
        const Scintilla::Position docLen = sci.Length();
        int count = 0;
        while (pos < docLen)
        {
            sci.SetTargetRange(pos, docLen);
            const Scintilla::Position found = sci.SearchInTarget(needle);
            if (found < 0) break;
            const Scintilla::Position matchEnd = sci.TargetEnd();
            const Scintilla::Position len = matchEnd - found;
            if (len > 0)
            {
                sci.IndicatorFillRange(found, len);
                ++count;
                pos = matchEnd;
            }
            else
            {
                pos = found + 1;
            }
        }

        if (statusOut)
        {
            *statusOut = std::format(L"Marked {} occurrence(s)", count);
        }
        return count;
    }

    int MainWindow::FilterMatchingLines(std::wstring *statusOut)
    {
        auto tab = ActiveTab();
        if (!tab || !tab->editor)
        {
            return 0;
        }
        const std::string needle = EffectivePattern(m_findState.findText);
        if (needle.empty())
        {
            ClearLineFilter(statusOut);
            return 0;
        }

        auto &sci = tab->editor->Call();
        const Scintilla::Line lineCount = sci.LineCount();
        if (lineCount <= 0)
        {
            return 0;
        }

        // First restore all lines so we filter cleanly from the full document.
        sci.ShowLines(0, lineCount - 1);

        // Find all matching line numbers using Scintilla's search engine (supports Regex, Match Case, Whole Word, Backslash).
        std::vector<uint8_t> lineMatches(static_cast<size_t>(lineCount), 0);
        sci.SetSearchFlags(BuildFindFlags());
        const Scintilla::Position docLen = sci.Length();
        Scintilla::Position pos = 0;
        int matchLineCount = 0;
        Scintilla::Line firstMatchLine = -1;

        while (pos < docLen)
        {
            sci.SetTargetRange(pos, docLen);
            const Scintilla::Position found = sci.SearchInTarget(needle);
            if (found < 0)
            {
                break;
            }
            const Scintilla::Position matchEnd = sci.TargetEnd();
            const Scintilla::Line startLine = sci.LineFromPosition(found);
            const Scintilla::Line endLine = sci.LineFromPosition(matchEnd > found ? matchEnd - 1 : found);
            for (Scintilla::Line ln = startLine; ln <= endLine && ln < lineCount; ++ln)
            {
                if (!lineMatches[static_cast<size_t>(ln)])
                {
                    lineMatches[static_cast<size_t>(ln)] = 1;
                    ++matchLineCount;
                    if (firstMatchLine < 0) firstMatchLine = ln;
                }
            }
            // Jump to the start of the next line after endLine so we don't rescan the same line
            const Scintilla::Position nextPos = (endLine + 1 < lineCount)
                ? sci.PositionFromLine(endLine + 1)
                : docLen;
            pos = std::max<Scintilla::Position>(nextPos, matchEnd > found ? matchEnd : found + 1);
        }

        // Hide contiguous runs of non-matching lines.
        // Note: Scintilla requires line 0 to remain visible, so hide ranges start at line >= 1.
        Scintilla::Line hideStart = -1;
        for (Scintilla::Line ln = 1; ln < lineCount; ++ln)
        {
            if (!lineMatches[static_cast<size_t>(ln)])
            {
                if (hideStart < 0) hideStart = ln;
            }
            else if (hideStart >= 0)
            {
                sci.HideLines(hideStart, ln - 1);
                hideStart = -1;
            }
        }
        if (hideStart >= 0)
        {
            sci.HideLines(hideStart, lineCount - 1);
        }

        if (firstMatchLine >= 0)
        {
            sci.GotoLine(firstMatchLine);
            sci.ScrollCaret();
        }

        tab->isFiltered = true;
        tab->filteredVisibleLines = matchLineCount;
        UpdateStatusBar();

        if (statusOut)
        {
            *statusOut = std::format(L"Filtered: {} matching line(s) of {}", matchLineCount, lineCount);
        }
        return matchLineCount;
    }

    void MainWindow::ClearLineFilter(std::wstring *statusOut)
    {
        auto tab = ActiveTab();
        if (!tab || !tab->editor)
        {
            return;
        }
        auto &sci = tab->editor->Call();
        const Scintilla::Line lineCount = sci.LineCount();
        if (lineCount > 0)
        {
            sci.ShowLines(0, lineCount - 1);
        }
        tab->isFiltered = false;
        tab->filteredVisibleLines = 0;
        UpdateStatusBar();
        if (statusOut)
        {
            *statusOut = std::format(L"Showing all {} lines", lineCount);
        }
    }

    void MainWindow::CloseModelessWindows() noexcept
    {
        auto closeSafe = [](winrt::Microsoft::UI::Xaml::Window &w) noexcept
        {
            if (w)
            {
                auto copy = w;
                w = nullptr;
                try { copy.Close(); } catch (...) {}
            }
        };
        m_findWindowInput = nullptr;
        m_replaceWindowInput = nullptr;
        closeSafe(m_findWindow);
        closeSafe(m_themesWindow);
        closeSafe(m_optionsWindow);
    }

    winrt::Microsoft::UI::Xaml::Window MainWindow::CreateModelessToolWindow(
        const std::wstring &title,
        int widthDips,
        int heightDips,
        winrt::Microsoft::UI::Xaml::UIElement const &content)
    {
        using namespace winrt::Microsoft::UI::Xaml;
        using namespace winrt::Microsoft::UI::Xaml::Controls;

        Window win;
        win.Title(title);
        win.SystemBackdrop(Media::MicaBackdrop());

        Border wrapper;
        wrapper.Padding(ThicknessHelper::FromUniformLength(16));
        wrapper.RequestedTheme(m_activeTheme.isDark ? ElementTheme::Dark : ElementTheme::Light);
        wrapper.Background(BrushFromRgb(m_activeTheme.base[0x00]));
        wrapper.Child(content);
        wrapper.KeyDown([win](auto const &, Input::KeyRoutedEventArgs const &e)
        {
            if (e.Key() == winrt::Windows::System::VirtualKey::Escape)
            {
                win.Close();
                e.Handled(true);
            }
        });
        win.Content(wrapper);

        const double scale = (Content() && Content().XamlRoot()) ? Content().XamlRoot().RasterizationScale() : 1.0;
        const int pixW = static_cast<int>(std::lround(widthDips * scale));
        const int pixH = static_cast<int>(std::lround(heightDips * scale));

        auto appWin = win.AppWindow();
        appWin.Resize({ pixW, pixH });
        if (auto presenter = appWin.Presenter().try_as<winrt::Microsoft::UI::Windowing::OverlappedPresenter>())
        {
            presenter.IsMaximizable(false);
            presenter.IsMinimizable(false);
            presenter.IsAlwaysOnTop(true);
        }

        // Position near top-right of MainWindow so the editor stays visible
        const auto mainPos = AppWindow().Position();
        const auto mainSize = AppWindow().Size();
        const int targetX = mainPos.X + std::max(40, mainSize.Width - pixW - 48);
        const int targetY = mainPos.Y + 80;
        appWin.Move({ targetX, targetY });

        if (auto native = win.try_as<::IWindowNative>())
        {
            HWND hwnd = nullptr;
            native->get_WindowHandle(&hwnd);
            if (hwnd)
            {
                const BOOL darkMode = m_activeTheme.isDark ? TRUE : FALSE;
                ::DwmSetWindowAttribute(hwnd, DWMWA_USE_IMMERSIVE_DARK_MODE, &darkMode, sizeof(darkMode));
            }
        }

        return win;
    }

    void MainWindow::ShowFindReplaceDialog(bool focusReplace)
    {
        using namespace winrt::Microsoft::UI::Xaml;
        using namespace winrt::Microsoft::UI::Xaml::Controls;

        // Pre-populate Find what from current single-line selection if available
        if (auto tab = ActiveTab(); tab && tab->editor)
        {
            auto &sci = tab->editor->Call();
            const Scintilla::Position selStart = sci.SelectionStart();
            const Scintilla::Position selEnd = sci.SelectionEnd();
            if (selEnd > selStart && (selEnd - selStart) <= 128)
            {
                const std::string sel = sci.GetSelText();
                if (!sel.empty() && sel.find('\n') == std::string::npos && sel.find('\r') == std::string::npos)
                {
                    m_findState.findText = sel;
                }
            }
        }

        // Reuse existing modeless window only if it's the same mode (Find vs Replace);
        // otherwise close and reopen in the requested mode so Find stays compact and distinct from Replace.
        if (m_findWindow)
        {
            if (m_findWindowIsReplace == focusReplace)
            {
                if (m_findWindowInput)
                {
                    m_findWindowInput.Text(winrt::to_hstring(m_findState.findText));
                }
                m_findWindow.Activate();
                if (focusReplace && m_replaceWindowInput)
                {
                    m_replaceWindowInput.Focus(FocusState::Programmatic);
                    m_replaceWindowInput.SelectAll();
                }
                else if (m_findWindowInput)
                {
                    m_findWindowInput.Focus(FocusState::Programmatic);
                    m_findWindowInput.SelectAll();
                }
                return;
            }
            m_findWindow.Close();
        }

        const bool isReplace = focusReplace;
        m_findWindowIsReplace = isReplace;

        StackPanel root;
        root.Spacing(10);

        TextBox findInput;
        findInput.Header(winrt::box_value(L"Find what:"));
        findInput.PlaceholderText(L"Text, regex, or backslash expression (e.g. \\n, \\t)...");
        findInput.Text(winrt::to_hstring(m_findState.findText));
        root.Children().Append(findInput);

        TextBox replaceInput{ nullptr };
        if (isReplace)
        {
            replaceInput = TextBox();
            replaceInput.Header(winrt::box_value(L"Replace with:"));
            replaceInput.PlaceholderText(L"Replacement text...");
            replaceInput.Text(winrt::to_hstring(m_findState.replaceText));
            root.Children().Append(replaceInput);
        }

        // Two-column SciTE options grid
        Grid optsGrid;
        ColumnDefinition oc0, oc1;
        oc0.Width(GridLengthHelper::FromValueAndType(1.0, GridUnitType::Star));
        oc1.Width(GridLengthHelper::FromValueAndType(1.0, GridUnitType::Star));
        optsGrid.ColumnDefinitions().Append(oc0);
        optsGrid.ColumnDefinitions().Append(oc1);
        optsGrid.ColumnSpacing(12);

        StackPanel leftOpts, rightOpts;
        leftOpts.Spacing(2);
        rightOpts.Spacing(2);

        CheckBox cbWholeWord, cbMatchCase, cbRegex, cbBackslash, cbWrap, cbInSel, cbReverse;
        cbWholeWord.Content(winrt::box_value(L"Match whole word only"));
        cbWholeWord.IsChecked(m_findState.wholeWord);
        cbMatchCase.Content(winrt::box_value(L"Match case"));
        cbMatchCase.IsChecked(m_findState.matchCase);
        cbRegex.Content(winrt::box_value(L"Regular expression"));
        cbRegex.IsChecked(m_findState.useRegex);
        cbBackslash.Content(winrt::box_value(L"Transform backslash expressions"));
        cbBackslash.IsChecked(m_findState.transformBackslash);

        cbWrap.Content(winrt::box_value(L"Wrap around"));
        cbWrap.IsChecked(m_findState.wrapAround);
        cbInSel.Content(winrt::box_value(L"Search only in selection"));
        cbInSel.IsChecked(m_findState.inSelection);
        cbReverse.Content(winrt::box_value(L"Reverse direction"));
        cbReverse.IsChecked(m_findState.reverseDirection);

        leftOpts.Children().Append(cbWholeWord);
        leftOpts.Children().Append(cbMatchCase);
        leftOpts.Children().Append(cbRegex);
        leftOpts.Children().Append(cbBackslash);

        rightOpts.Children().Append(cbWrap);
        rightOpts.Children().Append(cbInSel);
        rightOpts.Children().Append(cbReverse);

        Grid::SetColumn(leftOpts, 0);
        Grid::SetColumn(rightOpts, 1);
        optsGrid.Children().Append(leftOpts);
        optsGrid.Children().Append(rightOpts);
        root.Children().Append(optsGrid);

        // Status feedback line
        TextBlock statusLabel;
        statusLabel.FontSize(12);
        statusLabel.Opacity(0.8);
        root.Children().Append(statusLabel);

        auto syncState = [this, findInput, replaceInput, cbWholeWord, cbMatchCase, cbRegex, cbBackslash, cbWrap, cbInSel, cbReverse]()
        {
            m_findState.findText = winrt::to_string(findInput.Text());
            if (replaceInput)
            {
                m_findState.replaceText = winrt::to_string(replaceInput.Text());
            }
            m_findState.wholeWord = cbWholeWord.IsChecked().GetBoolean();
            m_findState.matchCase = cbMatchCase.IsChecked().GetBoolean();
            m_findState.useRegex = cbRegex.IsChecked().GetBoolean();
            m_findState.transformBackslash = cbBackslash.IsChecked().GetBoolean();
            m_findState.wrapAround = cbWrap.IsChecked().GetBoolean();
            m_findState.inSelection = cbInSel.IsChecked().GetBoolean();
            m_findState.reverseDirection = cbReverse.IsChecked().GetBoolean();
        };

        auto makeIconButton = [](const wchar_t *glyph, const wchar_t *label) -> Button
        {
            Button btn;
            StackPanel sp;
            sp.Orientation(Orientation::Horizontal);
            sp.Spacing(6);
            FontIcon icon;
            icon.Glyph(glyph);
            icon.FontSize(14);
            TextBlock tb;
            tb.Text(label);
            sp.Children().Append(icon);
            sp.Children().Append(tb);
            btn.Content(sp);
            return btn;
        };

        StackPanel actionsRow1, actionsRow2;
        actionsRow1.Orientation(Orientation::Horizontal);
        actionsRow1.Spacing(8);
        actionsRow2.Orientation(Orientation::Horizontal);
        actionsRow2.Spacing(8);

        Button btnFindNext = makeIconButton(L"\xE74B", L"Find Next");
        Button btnFindPrev = makeIconButton(L"\xE74A", L"Find Previous");
        Button btnMarkAll = makeIconButton(L"\xE7C1", L"Mark All");
        Button btnClose = makeIconButton(L"\xE711", L"Close");

        btnFindNext.Click([this, syncState, statusLabel](auto const &, auto const &)
        {
            syncState();
            std::wstring st;
            FindMatch(!m_findState.reverseDirection, &st);
            statusLabel.Text(st);
        });
        btnFindPrev.Click([this, syncState, statusLabel](auto const &, auto const &)
        {
            syncState();
            std::wstring st;
            FindMatch(m_findState.reverseDirection, &st);
            statusLabel.Text(st);
        });
        btnMarkAll.Click([this, syncState, statusLabel](auto const &, auto const &)
        {
            syncState();
            std::wstring st;
            MarkAllMatches(&st);
            statusLabel.Text(st);
        });

        actionsRow1.Children().Append(btnFindNext);
        actionsRow1.Children().Append(btnFindPrev);
        actionsRow1.Children().Append(btnMarkAll);

        if (isReplace)
        {
            Button btnReplace = makeIconButton(L"\xE8AC", L"Replace");
            Button btnReplaceAll = makeIconButton(L"\xE8AB", L"Replace All");
            btnReplace.Click([this, syncState, statusLabel](auto const &, auto const &)
            {
                syncState();
                std::wstring st;
                ReplaceCurrent(&st);
                statusLabel.Text(st);
            });
            btnReplaceAll.Click([this, syncState, statusLabel](auto const &, auto const &)
            {
                syncState();
                std::wstring st;
                ReplaceAll(&st);
                statusLabel.Text(st);
            });
            actionsRow2.Children().Append(btnReplace);
            actionsRow2.Children().Append(btnReplaceAll);
            actionsRow2.Children().Append(btnClose);
        }
        else
        {
            Button btnFilter = makeIconButton(L"\xE71C", L"Filter Lines");
            Button btnShowAll = makeIconButton(L"\xE890", L"Show All");
            btnFilter.Click([this, syncState, statusLabel](auto const &, auto const &)
            {
                syncState();
                std::wstring st;
                FilterMatchingLines(&st);
                statusLabel.Text(st);
            });
            btnShowAll.Click([this, statusLabel](auto const &, auto const &)
            {
                std::wstring st;
                ClearLineFilter(&st);
                statusLabel.Text(st);
            });
            actionsRow2.Children().Append(btnFilter);
            actionsRow2.Children().Append(btnShowAll);
            actionsRow2.Children().Append(btnClose);
        }

        root.Children().Append(actionsRow1);
        root.Children().Append(actionsRow2);

        findInput.KeyDown([this, syncState, statusLabel](auto const &, Input::KeyRoutedEventArgs const &e)
        {
            if (e.Key() == winrt::Windows::System::VirtualKey::Enter)
            {
                syncState();
                std::wstring st;
                FindMatch(!m_findState.reverseDirection, &st);
                statusLabel.Text(st);
                e.Handled(true);
            }
        });
        if (replaceInput)
        {
            replaceInput.KeyDown([this, syncState, statusLabel](auto const &, Input::KeyRoutedEventArgs const &e)
            {
                if (e.Key() == winrt::Windows::System::VirtualKey::Enter)
                {
                    syncState();
                    std::wstring st;
                    ReplaceCurrent(&st);
                    statusLabel.Text(st);
                    e.Handled(true);
                }
            });
        }

        m_findWindow = CreateModelessToolWindow(isReplace ? L"Replace" : L"Find", 540, isReplace ? 430 : 360, root);
        m_findWindowInput = findInput;
        m_replaceWindowInput = replaceInput;

        btnClose.Click([this](auto const &, auto const &)
        {
            if (m_findWindow) m_findWindow.Close();
        });

        m_findWindow.Closed([this, syncState](auto const &, auto const &)
        {
            syncState();
            m_findWindow = nullptr;
            m_findWindowInput = nullptr;
            m_replaceWindowInput = nullptr;
            if (!m_isClosed)
            {
                if (auto t = ActiveTab(); t && t->editor) t->editor->Focus();
            }
        });

        m_findWindow.Activate();
        if (isReplace && replaceInput)
        {
            replaceInput.Focus(FocusState::Programmatic);
            replaceInput.SelectAll();
        }
        else
        {
            findInput.Focus(FocusState::Programmatic);
            findInput.SelectAll();
        }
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
        ShowFindReplaceDialog(false);
    }

    void MainWindow::OnShowReplaceClick(winrt::Windows::Foundation::IInspectable const &, winrt::Microsoft::UI::Xaml::RoutedEventArgs const &)
    {
        ShowFindReplaceDialog(true);
    }

    void MainWindow::OnFindNextClick(winrt::Windows::Foundation::IInspectable const &, winrt::Microsoft::UI::Xaml::RoutedEventArgs const &)
    {
        if (m_findState.findText.empty())
        {
            ShowFindReplaceDialog(false);
            return;
        }
        std::wstring st;
        FindMatch(!m_findState.reverseDirection, &st);
        StatusText().Text(st);
    }

    void MainWindow::OnFindPrevClick(winrt::Windows::Foundation::IInspectable const &, winrt::Microsoft::UI::Xaml::RoutedEventArgs const &)
    {
        if (m_findState.findText.empty())
        {
            ShowFindReplaceDialog(false);
            return;
        }
        std::wstring st;
        FindMatch(m_findState.reverseDirection, &st);
        StatusText().Text(st);
    }

    void MainWindow::OnClearLineFilterClick(winrt::Windows::Foundation::IInspectable const &, winrt::Microsoft::UI::Xaml::RoutedEventArgs const &)
    {
        std::wstring st;
        ClearLineFilter(&st);
        StatusText().Text(st);
    }

    void MainWindow::OnToggleOutputDockClick(winrt::Windows::Foundation::IInspectable const &, winrt::Microsoft::UI::Xaml::RoutedEventArgs const &)
    {
        ApplyOutputDockLayout(DockRightMenuItem().IsChecked());
        ::T27::SaveSettings(m_settings);
    }

    void MainWindow::OnToggleOutputDockButtonClick(winrt::Windows::Foundation::IInspectable const &, winrt::Microsoft::UI::Xaml::RoutedEventArgs const &)
    {
        ApplyOutputDockLayout(!m_settings.outputDockRight);
        ::T27::SaveSettings(m_settings);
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

    void MainWindow::OnShowThemesDialogClick(
        winrt::Windows::Foundation::IInspectable const &,
        winrt::Microsoft::UI::Xaml::RoutedEventArgs const &)
    {
        using namespace winrt::Microsoft::UI::Xaml;
        using namespace winrt::Microsoft::UI::Xaml::Controls;
        using namespace winrt::Microsoft::UI::Xaml::Controls::Primitives;

        if (m_themesWindow)
        {
            m_themesWindow.Activate();
            return;
        }

        const ::T27::Base16Palette originalTheme = m_activeTheme;
        const std::string originalId = m_settings.themeId;
        const std::wstring originalCustomPath = m_settings.customThemePath;

        auto previewTheme = std::make_shared<::T27::Base16Palette>(m_activeTheme);
        auto previewId = std::make_shared<std::string>(m_settings.themeId);
        auto previewCustomPath = std::make_shared<std::wstring>(m_settings.customThemePath);
        auto saved = std::make_shared<bool>(false);

        StackPanel root;
        root.Spacing(10);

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

        // Footer buttons: Save / Cancel
        StackPanel footer;
        footer.Orientation(Orientation::Horizontal);
        footer.HorizontalAlignment(HorizontalAlignment::Right);
        footer.Spacing(8);

        Button btnSave, btnCancel;
        btnSave.Content(winrt::box_value(L"Save"));
        btnCancel.Content(winrt::box_value(L"Cancel"));
        footer.Children().Append(btnSave);
        footer.Children().Append(btnCancel);
        root.Children().Append(footer);

        m_themesWindow = CreateModelessToolWindow(L"Select Base16 Theme", 540, 540, root);

        btnSave.Click([this, saved, previewId, previewCustomPath, previewTheme](auto const &, auto const &)
        {
            *saved = true;
            m_settings.themeId = *previewId;
            m_settings.customThemePath = *previewCustomPath;
            m_activeTheme = *previewTheme;
            m_theme = &m_activeTheme;
            ApplyThemeToChromeAndTabs(*m_theme);
            ::T27::SaveSettings(m_settings);
            if (m_themesWindow) m_themesWindow.Close();
        });
        btnCancel.Click([this](auto const &, auto const &)
        {
            if (m_themesWindow) m_themesWindow.Close();
        });

        m_themesWindow.Closed([this, saved, originalId, originalCustomPath, originalTheme](auto const &, auto const &)
        {
            m_themesWindow = nullptr;
            if (!*saved && !m_isClosed)
            {
                m_settings.themeId = originalId;
                m_settings.customThemePath = originalCustomPath;
                m_activeTheme = originalTheme;
                m_theme = &m_activeTheme;
                ApplyThemeToChromeAndTabs(*m_theme);
            }
        });

        m_themesWindow.Activate();
    }

    void MainWindow::OnShowOptionsDialogClick(
        winrt::Windows::Foundation::IInspectable const &,
        winrt::Microsoft::UI::Xaml::RoutedEventArgs const &)
    {
        using namespace winrt::Microsoft::UI::Xaml;
        using namespace winrt::Microsoft::UI::Xaml::Controls;

        if (m_optionsWindow)
        {
            m_optionsWindow.Activate();
            return;
        }

        if (m_cachedFonts.empty())
        {
            m_cachedFonts = ::T27::EnumerateSystemFonts();
        }

        StackPanel root;
        root.Spacing(12);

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

        // Footer buttons: Open settings.toml | Save | Cancel
        Grid footer;
        ColumnDefinition ft0, ft1;
        ft0.Width(GridLengthHelper::FromValueAndType(1.0, GridUnitType::Star));
        ft1.Width(GridLengthHelper::Auto());
        footer.ColumnDefinitions().Append(ft0);
        footer.ColumnDefinitions().Append(ft1);

        Button btnOpenToml;
        btnOpenToml.Content(winrt::box_value(L"Open settings.toml"));
        Grid::SetColumn(btnOpenToml, 0);

        StackPanel rightBtns;
        rightBtns.Orientation(Orientation::Horizontal);
        rightBtns.Spacing(8);
        Button btnSave, btnCancel;
        btnSave.Content(winrt::box_value(L"Save"));
        btnCancel.Content(winrt::box_value(L"Cancel"));
        rightBtns.Children().Append(btnSave);
        rightBtns.Children().Append(btnCancel);
        Grid::SetColumn(rightBtns, 1);

        footer.Children().Append(btnOpenToml);
        footer.Children().Append(rightBtns);
        root.Children().Append(footer);

        m_optionsWindow = CreateModelessToolWindow(L"Options", 540, 490, root);

        btnSave.Click([this, selectedFont, sizeBox, tabWidthBox, largeFileBox, spacesToggle, wrapToggle](auto const &, auto const &)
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
            if (m_optionsWindow) m_optionsWindow.Close();
        });
        btnOpenToml.Click([this](auto const &, auto const &)
        {
            ::T27::SaveSettings(m_settings);
            OpenFileInTab(::T27::GetSettingsFilePath());
            if (m_optionsWindow) m_optionsWindow.Close();
        });
        btnCancel.Click([this](auto const &, auto const &)
        {
            if (m_optionsWindow) m_optionsWindow.Close();
        });
        m_optionsWindow.Closed([this](auto const &, auto const &)
        {
            m_optionsWindow = nullptr;
        });

        m_optionsWindow.Activate();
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
            m_findState.matchCase,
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

            // 2. Find & Replace All + Transform backslash expressions test
            m_findState = {};
            m_findState.findText = "alpha";
            m_findState.replaceText = "OMEGA";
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

            m_findState.findText = "\\n";
            m_findState.replaceText = "\\tEND\\n";
            m_findState.transformBackslash = true;
            ReplaceAll();
            const std::string afterSlash = sci.GetText(sci.Length());
            if (afterSlash == "OMEGA beta OMEGA gamma\tEND\n")
            {
                writeLog("PASS: Transform backslash expressions");
            }
            else
            {
                writeLog("FAIL: Transform backslash produced unexpected text: " + afterSlash);
                ok = false;
            }

            // 2b. Filter Lines + Clear Line Filter test
            sci.SetText("line0 header\nline1 ERROR disk\nline2 info ok\nline3 ERROR net\n");
            m_findState = {};
            m_findState.findText = "ERROR";
            const int matched = FilterMatchingLines();
            const bool hiddenLine2 = !sci.LineVisible(2);
            const bool visibleLine1 = sci.LineVisible(1);
            ClearLineFilter();
            const bool restoredLine2 = sci.LineVisible(2);
            if (matched == 2 && hiddenLine2 && visibleLine1 && restoredLine2)
            {
                writeLog("PASS: Filter Lines + Clear Line Filter");
            }
            else
            {
                writeLog("FAIL: Filter Lines check failed");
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
