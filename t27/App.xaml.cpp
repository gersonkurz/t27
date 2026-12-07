#include "pch.h"
#include "App.xaml.h"
#include "MainWindow.xaml.h"

#include <shellapi.h>
#include <string>
#include <vector>

using namespace winrt;
using namespace Microsoft::UI::Xaml;

namespace winrt::T27::implementation
{
    App::App()
    {
#if defined(_DEBUG) && !defined(DISABLE_XAML_GENERATED_BREAK_ON_UNHANDLED_EXCEPTION)
        UnhandledException([](IInspectable const &, UnhandledExceptionEventArgs const &e)
        {
            if (IsDebuggerPresent())
            {
                auto errorMessage = e.Message();
                __debugbreak();
            }
        });
#endif
    }

    void App::OnLaunched(LaunchActivatedEventArgs const &)
    {
        auto mainWindowImpl = make_self<MainWindow>();
        m_window = *mainWindowImpl;
        m_window.Activate();

        int argc = 0;
        LPWSTR *argv = ::CommandLineToArgvW(::GetCommandLineW(), &argc);
        if (argv)
        {
            bool runSelfTest = false;
            std::wstring selfTestLog = L"temp\\selftest.log";
            std::vector<std::wstring> files;

            for (int i = 1; i < argc; ++i)
            {
                const std::wstring arg = argv[i];
                if (arg == L"--selftest")
                {
                    runSelfTest = true;
                }
                else if (arg == L"--selftest-log" && i + 1 < argc)
                {
                    selfTestLog = argv[++i];
                }
                else if (!arg.empty() && arg[0] != L'-')
                {
                    files.push_back(arg);
                }
            }
            ::LocalFree(argv);

            if (runSelfTest)
            {
                mainWindowImpl->RunSelfTest(selfTestLog);
            }
            else if (!files.empty())
            {
                mainWindowImpl->OpenStartupFiles(files);
            }
        }
    }
}
