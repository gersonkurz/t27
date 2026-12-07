#pragma once

#include <memory>
#include "MainWindow.g.h"
#include "ScintillaControl.h"

namespace winrt::T27::implementation
{
    struct MainWindow : MainWindowT<MainWindow>
    {
        MainWindow();

    private:
        void ConfigureEditor();
        void UpdateCaretStatus();

        std::shared_ptr<ScintillaWinUI::ScintillaControl> m_editor;
    };
}

namespace winrt::T27::factory_implementation
{
    struct MainWindow : MainWindowT<MainWindow, implementation::MainWindow>
    {
    };
}
