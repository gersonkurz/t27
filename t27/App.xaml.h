#pragma once

#include "App.xaml.g.h"

namespace winrt::T27::implementation
{
    struct App : AppT<App>
    {
        App();

        void OnLaunched(Microsoft::UI::Xaml::LaunchActivatedEventArgs const &args);

    private:
        winrt::Microsoft::UI::Xaml::Window m_window{ nullptr };
    };
}
