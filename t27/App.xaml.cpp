#include "pch.h"
#include "App.xaml.h"
#include "MainWindow.xaml.h"

#include <shellapi.h>
#include <string>
#include <vector>
#include "PerfLog.h"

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
        // Enable performance log before MainWindow creation if --log or T27_LOG is set.
        int argc = 0;
        LPWSTR *argv = ::CommandLineToArgvW(::GetCommandLineW(), &argc);
        bool runSelfTest = false;
        std::wstring selfTestLog = L"temp\\selftest.log";
        std::wstring perfLogPath;
        std::vector<std::wstring> files;

        wchar_t envBuf[MAX_PATH]{};
        if (::GetEnvironmentVariableW(L"T27_LOG", envBuf, MAX_PATH) > 0)
        {
            perfLogPath = (wcscmp(envBuf, L"1") == 0) ? L"temp\\t27_perf.log" : std::wstring(envBuf);
        }

        if (argv)
        {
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
                else if (arg == L"--log")
                {
                    if (i + 1 < argc && argv[i + 1][0] != L'-')
                    {
                        perfLogPath = argv[++i];
                    }
                    else
                    {
                        perfLogPath = L"temp\\t27_perf.log";
                    }
                }
                else if (!arg.empty() && arg[0] != L'-')
                {
                    files.push_back(arg);
                }
            }
            ::LocalFree(argv);
        }

        if (!perfLogPath.empty())
        {
            ScintillaWinUI::EnablePerfLog(perfLogPath.c_str());
            ScintillaWinUI::PerfLogf("APP_LAUNCHED");
        }

        auto mainWindowImpl = make_self<MainWindow>();
        m_window = *mainWindowImpl;
        m_window.Activate();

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
