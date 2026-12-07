#include "pch.h"
#include "MainWindow.xaml.h"
#if __has_include("MainWindow.g.cpp")
#include "MainWindow.g.cpp"
#endif

#include <format>
#include "ILexer.h"
#include "Lexilla.h"
#include "ScintillaWinUI.h"

namespace winrt::T27::implementation
{
    MainWindow::MainWindow()
    {
        InitializeComponent();

        const int lexerCount = GetLexerCount();
        const auto version = winrt::to_hstring(ScintillaWinUI::VersionTag());
        const auto status = std::format(L"{} | Lexilla ({} lexers)", std::wstring_view{ version }, lexerCount);
        StatusText().Text(status);
    }
}
