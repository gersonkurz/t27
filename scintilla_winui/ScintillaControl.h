#pragma once

#include <array>
#include <functional>
#include <memory>

#include <winrt/Windows.UI.Text.Core.h>
#include <winrt/Microsoft.UI.Dispatching.h>
#include <winrt/Microsoft.UI.Xaml.h>
#include <winrt/Microsoft.UI.Xaml.Controls.h>
#include <winrt/Microsoft.UI.Xaml.Controls.Primitives.h>
#include <winrt/Microsoft.UI.Xaml.Input.h>

#include "ScintillaWinUI.h"

namespace Scintilla::Internal
{
    class SwapChainRenderer;
}

namespace ScintillaWinUI
{
    // Native WinUI 3 editor control hosting a SwapChainPanel + native WinUI ScrollBars,
    // backed by ScintillaWinUIHost (ScintillaBase + Direct2D/DirectWrite).
    class ScintillaControl
        : public std::enable_shared_from_this<ScintillaControl>
        , private Scintilla::Internal::IWinUIControlCallbacks
    {
    public:
        static std::shared_ptr<ScintillaControl> Create();
        ~ScintillaControl() noexcept override;

        ScintillaControl(const ScintillaControl &) = delete;
        ScintillaControl &operator=(const ScintillaControl &) = delete;

        winrt::Microsoft::UI::Xaml::FrameworkElement RootElement() const noexcept;
        Scintilla::ScintillaCall &Call() noexcept;
        Scintilla::sptr_t Send(Scintilla::Message message, Scintilla::uptr_t wParam = 0, Scintilla::sptr_t lParam = 0);

        void SetNotifyCallback(std::function<void(const Scintilla::NotificationData &)> callback);
        void Focus();
        void Shutdown() noexcept;

    private:
        ScintillaControl();
        void Initialize();

        // IWinUIControlCallbacks
        void RequestRepaint() noexcept override;
        void UpdateScrollBars(const Scintilla::Internal::ScrollBarState &state) noexcept override;
        void SetCursor(Scintilla::Internal::Window::Cursor cursor) noexcept override;
        void SetPointerCapture(bool capture) noexcept override;
        bool HasPointerCapture() const noexcept override;
        bool IsTimerRunning(int reasonIndex) const noexcept override;
        void StartTimer(int reasonIndex, int millis) noexcept override;
        void StopTimer(int reasonIndex) noexcept override;
        void SetIdleActive(bool active) noexcept override;
        int GetDpi() const noexcept override;

        void DoPaint();
        void ScheduleIdleStep();
        void UpdateSizeAndScale();
        void ShowContextMenu(float x, float y);
        void InitializeImeContext() noexcept;
        Scintilla::KeyMod CurrentModifiers() const noexcept;

        winrt::Microsoft::UI::Dispatching::DispatcherQueue m_dispatcher{ nullptr };
        winrt::Microsoft::UI::Xaml::Controls::Grid m_rootGrid{ nullptr };
        winrt::Microsoft::UI::Xaml::Controls::ContentControl m_focusHost{ nullptr };
        winrt::Microsoft::UI::Xaml::Controls::SwapChainPanel m_swapChainPanel{ nullptr };
        winrt::Microsoft::UI::Xaml::Controls::Primitives::ScrollBar m_vScroll{ nullptr };
        winrt::Microsoft::UI::Xaml::Controls::Primitives::ScrollBar m_hScroll{ nullptr };

        std::unique_ptr<Scintilla::Internal::SwapChainRenderer> m_renderer;
        std::unique_ptr<Scintilla::Internal::ScintillaWinUIHost> m_host;

        static constexpr size_t kTimerCount = 5;
        std::array<winrt::Microsoft::UI::Dispatching::DispatcherQueueTimer, kTimerCount> m_timers{
            nullptr, nullptr, nullptr, nullptr, nullptr
        };

        winrt::Windows::UI::Text::Core::CoreTextEditContext m_editContext{ nullptr };
        uint16_t m_pendingHighSurrogate = 0;
        winrt::Microsoft::UI::Xaml::Input::Pointer m_capturedPointer{ nullptr };
        bool m_hasPointerCapture = false;
        bool m_paintScheduled = false;
        bool m_idleActive = false;
        bool m_idleScheduled = false;
        bool m_updatingScrollBars = false;
        bool m_isShutdown = false;
        Scintilla::Internal::Window::Cursor m_currentCursor = Scintilla::Internal::Window::Cursor::text;
    };
}
