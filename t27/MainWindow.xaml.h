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
        void OnCloseFindClick(winrt::Windows::Foundation::IInspectable const &, winrt::Microsoft::UI::Xaml::RoutedEventArgs const &);
        void OnFindNextClick(winrt::Windows::Foundation::IInspectable const &, winrt::Microsoft::UI::Xaml::RoutedEventArgs const &);
        void OnFindPrevClick(winrt::Windows::Foundation::IInspectable const &, winrt::Microsoft::UI::Xaml::RoutedEventArgs const &);
        void OnReplaceOneClick(winrt::Windows::Foundation::IInspectable const &, winrt::Microsoft::UI::Xaml::RoutedEventArgs const &);
        void OnReplaceAllClick(winrt::Windows::Foundation::IInspectable const &, winrt::Microsoft::UI::Xaml::RoutedEventArgs const &);
        void OnFindBoxKeyDown(winrt::Windows::Foundation::IInspectable const &, winrt::Microsoft::UI::Xaml::Input::KeyRoutedEventArgs const &);
        void OnReplaceBoxKeyDown(winrt::Windows::Foundation::IInspectable const &, winrt::Microsoft::UI::Xaml::Input::KeyRoutedEventArgs const &);
        void OnFindTextChanged(winrt::Windows::Foundation::IInspectable const &, winrt::Microsoft::UI::Xaml::Controls::TextChangedEventArgs const &);

        void OnToggleWordWrapClick(winrt::Windows::Foundation::IInspectable const &, winrt::Microsoft::UI::Xaml::RoutedEventArgs const &);
        void OnToggleWordWrapToolbarClick(winrt::Windows::Foundation::IInspectable const &, winrt::Microsoft::UI::Xaml::RoutedEventArgs const &);
        void OnZoomInClick(winrt::Windows::Foundation::IInspectable const &, winrt::Microsoft::UI::Xaml::RoutedEventArgs const &);
        void OnZoomOutClick(winrt::Windows::Foundation::IInspectable const &, winrt::Microsoft::UI::Xaml::RoutedEventArgs const &);
        void OnZoomResetClick(winrt::Windows::Foundation::IInspectable const &, winrt::Microsoft::UI::Xaml::RoutedEventArgs const &);
        void OnElevateClick(winrt::Windows::Foundation::IInspectable const &, winrt::Microsoft::UI::Xaml::RoutedEventArgs const &);
        winrt::Windows::Foundation::IAsyncAction OnAboutClick(winrt::Windows::Foundation::IInspectable const &, winrt::Microsoft::UI::Xaml::RoutedEventArgs const &);
        winrt::Windows::Foundation::IAsyncAction OnShowThemesDialogClick(winrt::Windows::Foundation::IInspectable const &, winrt::Microsoft::UI::Xaml::RoutedEventArgs const &);
        winrt::Windows::Foundation::IAsyncAction OnShowOptionsDialogClick(winrt::Windows::Foundation::IInspectable const &, winrt::Microsoft::UI::Xaml::RoutedEventArgs const &);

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
        void ApplyThemeToChromeAndTabs(const ::T27::Base16Palette &theme);
        void UpdateTitleBarRegions();
        void ApplyWordWrapSetting(bool enabled);
        void ConfigureTabEditor(const std::shared_ptr<::T27::DocumentTab> &tab);
        void UpdateTabHeader(const std::shared_ptr<::T27::DocumentTab> &tab);
        void UpdateStatusBar();

        bool FindMatch(bool forward, bool incremental);
        void ReplaceCurrent();
        void ReplaceAll();
        Scintilla::FindOption CurrentFindFlags() noexcept;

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
    };
}

namespace winrt::T27::factory_implementation
{
    struct MainWindow : MainWindowT<MainWindow, implementation::MainWindow>
    {
    };
}
