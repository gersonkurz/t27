#pragma once

#include <memory>
#include <string>
#include <vector>

#include "MainWindow.g.h"
#include "DocumentTab.h"
#include "Settings.h"
#include "Theme.h"
#include "WorkspaceTools.h"

namespace winrt::T27::implementation
{
    struct MainWindow : MainWindowT<MainWindow>
    {
        MainWindow();

        // Command-line startup helpers
        void OpenStartupFiles(const std::vector<std::wstring> &paths);
        void RunSelfTest(const std::wstring &logPath);

        // Menu & UI event handlers
        void OnNewTabClick(winrt::Windows::Foundation::IInspectable const &, winrt::Microsoft::UI::Xaml::RoutedEventArgs const &);
        void OnOpenClick(winrt::Windows::Foundation::IInspectable const &, winrt::Microsoft::UI::Xaml::RoutedEventArgs const &);
        void OnSaveClick(winrt::Windows::Foundation::IInspectable const &, winrt::Microsoft::UI::Xaml::RoutedEventArgs const &);
        void OnSaveAsClick(winrt::Windows::Foundation::IInspectable const &, winrt::Microsoft::UI::Xaml::RoutedEventArgs const &);
        void OnCloseTabClick(winrt::Windows::Foundation::IInspectable const &, winrt::Microsoft::UI::Xaml::RoutedEventArgs const &);
        void OnExitClick(winrt::Windows::Foundation::IInspectable const &, winrt::Microsoft::UI::Xaml::RoutedEventArgs const &);

        void OnUndoClick(winrt::Windows::Foundation::IInspectable const &, winrt::Microsoft::UI::Xaml::RoutedEventArgs const &);
        void OnRedoClick(winrt::Windows::Foundation::IInspectable const &, winrt::Microsoft::UI::Xaml::RoutedEventArgs const &);
        void OnCutClick(winrt::Windows::Foundation::IInspectable const &, winrt::Microsoft::UI::Xaml::RoutedEventArgs const &);
        void OnCopyClick(winrt::Windows::Foundation::IInspectable const &, winrt::Microsoft::UI::Xaml::RoutedEventArgs const &);
        void OnPasteClick(winrt::Windows::Foundation::IInspectable const &, winrt::Microsoft::UI::Xaml::RoutedEventArgs const &);
        void OnSelectAllClick(winrt::Windows::Foundation::IInspectable const &, winrt::Microsoft::UI::Xaml::RoutedEventArgs const &);

        void OnShowFindClick(winrt::Windows::Foundation::IInspectable const &, winrt::Microsoft::UI::Xaml::RoutedEventArgs const &);
        void OnShowReplaceClick(winrt::Windows::Foundation::IInspectable const &, winrt::Microsoft::UI::Xaml::RoutedEventArgs const &);
        void OnFindNextClick(winrt::Windows::Foundation::IInspectable const &, winrt::Microsoft::UI::Xaml::RoutedEventArgs const &);
        void OnFindPrevClick(winrt::Windows::Foundation::IInspectable const &, winrt::Microsoft::UI::Xaml::RoutedEventArgs const &);
        void OnClearLineFilterClick(winrt::Windows::Foundation::IInspectable const &, winrt::Microsoft::UI::Xaml::RoutedEventArgs const &);

        void OnToggleWordWrapClick(winrt::Windows::Foundation::IInspectable const &, winrt::Microsoft::UI::Xaml::RoutedEventArgs const &);
        void OnToggleWordWrapToolbarClick(winrt::Windows::Foundation::IInspectable const &, winrt::Microsoft::UI::Xaml::RoutedEventArgs const &);
        void OnToggleOutputDockClick(winrt::Windows::Foundation::IInspectable const &, winrt::Microsoft::UI::Xaml::RoutedEventArgs const &);
        void OnToggleOutputDockButtonClick(winrt::Windows::Foundation::IInspectable const &, winrt::Microsoft::UI::Xaml::RoutedEventArgs const &);
        void OnZoomInClick(winrt::Windows::Foundation::IInspectable const &, winrt::Microsoft::UI::Xaml::RoutedEventArgs const &);
        void OnZoomOutClick(winrt::Windows::Foundation::IInspectable const &, winrt::Microsoft::UI::Xaml::RoutedEventArgs const &);
        void OnZoomResetClick(winrt::Windows::Foundation::IInspectable const &, winrt::Microsoft::UI::Xaml::RoutedEventArgs const &);
        void OnElevateClick(winrt::Windows::Foundation::IInspectable const &, winrt::Microsoft::UI::Xaml::RoutedEventArgs const &);
        winrt::Windows::Foundation::IAsyncAction OnAboutClick(winrt::Windows::Foundation::IInspectable const &, winrt::Microsoft::UI::Xaml::RoutedEventArgs const &);
        void OnShowThemesDialogClick(winrt::Windows::Foundation::IInspectable const &, winrt::Microsoft::UI::Xaml::RoutedEventArgs const &);
        void OnShowOptionsDialogClick(winrt::Windows::Foundation::IInspectable const &, winrt::Microsoft::UI::Xaml::RoutedEventArgs const &);

        void OnAddTabButtonClick(winrt::Microsoft::UI::Xaml::Controls::TabView const &, winrt::Windows::Foundation::IInspectable const &);
        void OnTabCloseRequested(winrt::Microsoft::UI::Xaml::Controls::TabView const &, winrt::Microsoft::UI::Xaml::Controls::TabViewTabCloseRequestedEventArgs const &);
        void OnTabSelectionChanged(winrt::Windows::Foundation::IInspectable const &, winrt::Microsoft::UI::Xaml::Controls::SelectionChangedEventArgs const &);

        // Drag-and-drop & Bottom Panel (Find in Files / Output)
        void OnRootDragOver(winrt::Windows::Foundation::IInspectable const &, winrt::Microsoft::UI::Xaml::DragEventArgs const &);
        winrt::Windows::Foundation::IAsyncAction OnRootDrop(winrt::Windows::Foundation::IInspectable const &, winrt::Microsoft::UI::Xaml::DragEventArgs const &);
        void OnShowFindInFilesClick(winrt::Windows::Foundation::IInspectable const &, winrt::Microsoft::UI::Xaml::RoutedEventArgs const &);
        void OnShowOutputClick(winrt::Windows::Foundation::IInspectable const &, winrt::Microsoft::UI::Xaml::RoutedEventArgs const &);
        void OnCloseBottomPanelClick(winrt::Windows::Foundation::IInspectable const &, winrt::Microsoft::UI::Xaml::RoutedEventArgs const &);
        void OnRunFindInFilesClick(winrt::Windows::Foundation::IInspectable const &, winrt::Microsoft::UI::Xaml::RoutedEventArgs const &);
        void OnRunCommandClick(winrt::Windows::Foundation::IInspectable const &, winrt::Microsoft::UI::Xaml::RoutedEventArgs const &);
        void OnBottomResultItemClick(winrt::Windows::Foundation::IInspectable const &, winrt::Microsoft::UI::Xaml::Controls::ItemClickEventArgs const &);

    private:
        std::shared_ptr<::T27::DocumentTab> CreateNewTab(const std::wstring &title, const std::string &lexerName, bool selectTab = true);
        void OpenFileInTab(const std::wstring &filePath, std::function<void(bool, double)> onFinished = nullptr);
        bool SaveTab(const std::shared_ptr<::T27::DocumentTab> &tab, bool promptForPath);
        void CloseTab(const std::shared_ptr<::T27::DocumentTab> &tab);
        std::shared_ptr<::T27::DocumentTab> ActiveTab() noexcept;

        void PopulateThemeMenu();
        void PopulateRecentFilesMenus();
        void AddToRecentFiles(const std::wstring &filePath);
        void ApplyThemeToChromeAndTabs(const ::T27::Base16Palette &theme);
        void UpdateTitleBarRegions();
        void ApplyWordWrapSetting(bool enabled);
        void ApplyOutputDockLayout(bool dockRight);
        void ConfigureTabEditor(const std::shared_ptr<::T27::DocumentTab> &tab);
        void UpdateTabHeader(const std::shared_ptr<::T27::DocumentTab> &tab);
        void UpdateStatusBar();

        struct FindState
        {
            std::string findText;
            std::string replaceText;
            bool matchCase = false;
            bool wholeWord = false;
            bool useRegex = false;
            bool transformBackslash = false;
            bool wrapAround = true;
            bool inSelection = false;
            bool reverseDirection = false;
        };

        void ShowFindReplaceDialog(bool focusReplace);
        winrt::Microsoft::UI::Xaml::Window CreateModelessToolWindow(
            const std::wstring &title,
            int widthDips,
            int heightDips,
            winrt::Microsoft::UI::Xaml::UIElement const &content);
        void CloseModelessWindows() noexcept;
        std::string EffectivePattern(const std::string &raw) const;
        Scintilla::FindOption BuildFindFlags() const noexcept;
        bool FindMatch(bool forward, std::wstring *statusOut = nullptr);
        bool ReplaceCurrent(std::wstring *statusOut = nullptr);
        int ReplaceAll(std::wstring *statusOut = nullptr);
        int MarkAllMatches(std::wstring *statusOut = nullptr);
        int FilterMatchingLines(std::wstring *statusOut = nullptr);
        void ClearLineFilter(std::wstring *statusOut = nullptr);

        HWND GetWindowHwnd() noexcept;
        std::wstring ShowOpenFileDialog();
        std::wstring ShowSaveFileDialog(const std::wstring &defaultName);

        void OpenFileAtLine(const std::wstring &filePath, int lineNumber);
        std::wstring DefaultWorkspaceFolder();

        ::T27::AppSettings m_settings;
        ::T27::Base16Palette m_activeTheme;
        const ::T27::Base16Palette *m_theme = nullptr;
        std::vector<::T27::SystemFontInfo> m_cachedFonts;
        std::vector<std::shared_ptr<::T27::DocumentTab>> m_tabs;
        int m_untitledCounter = 1;
        bool m_isElevated = false;
        bool m_isClosed = false;
        winrt::Microsoft::UI::Dispatching::DispatcherQueue m_dispatcher{ nullptr };

        struct BottomEntry
        {
            std::wstring filePath;
            int lineNumber = 0;
        };
        std::vector<BottomEntry> m_bottomEntries;
        std::shared_ptr<std::atomic<bool>> m_bottomTaskCancel;
        FindState m_findState;

        // Modeless tool windows
        winrt::Microsoft::UI::Xaml::Window m_findWindow{ nullptr };
        bool m_findWindowIsReplace = false;
        winrt::Microsoft::UI::Xaml::Controls::TextBox m_findWindowInput{ nullptr };
        winrt::Microsoft::UI::Xaml::Controls::TextBox m_replaceWindowInput{ nullptr };
        winrt::Microsoft::UI::Xaml::Window m_themesWindow{ nullptr };
        winrt::Microsoft::UI::Xaml::Window m_optionsWindow{ nullptr };
    };
}

namespace winrt::T27::factory_implementation
{
    struct MainWindow : MainWindowT<MainWindow, implementation::MainWindow>
    {
    };
}
