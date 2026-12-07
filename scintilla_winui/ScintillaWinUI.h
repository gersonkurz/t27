#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

#include "ScintillaTypes.h"
#include "ScintillaMessages.h"
#include "ScintillaStructures.h"
#include "ScintillaCall.h"
#include "Geometry.h"
#include "Platform.h"
#include "PlatWinUI.h"

struct ID2D1DeviceContext;

namespace ScintillaWinUI
{
    const char *VersionTag() noexcept;
}

namespace Scintilla::Internal
{
    struct ScrollBarState
    {
        double verticalMax = 0.0;
        double verticalViewport = 1.0;
        double verticalValue = 0.0;
        bool verticalVisible = false;

        double horizontalMax = 0.0;
        double horizontalViewport = 1.0;
        double horizontalValue = 0.0;
        bool horizontalVisible = false;
    };

    class IWinUIControlCallbacks
    {
    public:
        virtual ~IWinUIControlCallbacks() noexcept = default;

        virtual void RequestRepaint() noexcept = 0;
        virtual void UpdateScrollBars(const ScrollBarState &state) noexcept = 0;
        virtual void SetCursor(Window::Cursor cursor) noexcept = 0;
        virtual void SetPointerCapture(bool capture) noexcept = 0;
        virtual bool HasPointerCapture() const noexcept = 0;
        virtual bool IsTimerRunning(int reasonIndex) const noexcept = 0;
        virtual void StartTimer(int reasonIndex, int millis) noexcept = 0;
        virtual void StopTimer(int reasonIndex) noexcept = 0;
        virtual void SetIdleActive(bool active) noexcept = 0;
        virtual int GetDpi() const noexcept = 0;
    };

    class ScintillaWinUIImpl;

    // Public C++ facade over ScintillaBase for WinUI 3.
    // Keeps upstream internal Scintilla headers out of T27's include graph.
    class ScintillaWinUIHost
    {
    public:
        explicit ScintillaWinUIHost(IWinUIControlCallbacks *callbacks);
        ~ScintillaWinUIHost() noexcept;

        ScintillaWinUIHost(const ScintillaWinUIHost &) = delete;
        ScintillaWinUIHost &operator=(const ScintillaWinUIHost &) = delete;

        Scintilla::ScintillaCall &Call() noexcept;
        Scintilla::sptr_t WndProc(Scintilla::Message message, Scintilla::uptr_t wParam = 0, Scintilla::sptr_t lParam = 0);

        void SetNotifyCallback(std::function<void(const Scintilla::NotificationData &)> callback);

        // Layout & Painting
        void SetViewportSize(float widthDips, float heightDips);
        bool HasPendingPaint() const noexcept;
        // Paints into the provided Direct2D context and returns the painted DIP rect (if any).
        std::optional<PRectangle> Paint(ID2D1DeviceContext *d2dContext);

        // Input events (coordinates in DIPs relative to the SwapChainPanel)
        void OnPointerPressed(float x, float y, unsigned int timestampMs, Scintilla::KeyMod modifiers, bool rightButton);
        void OnPointerMoved(float x, float y, unsigned int timestampMs, Scintilla::KeyMod modifiers);
        void OnPointerReleased(float x, float y, unsigned int timestampMs, Scintilla::KeyMod modifiers);
        void OnPointerWheel(int delta, bool horizontal, Scintilla::KeyMod modifiers);
        bool OnKeyDown(Scintilla::Keys key, Scintilla::KeyMod modifiers);
        void OnCharacterReceived(char32_t codePoint);
        void OnFocusChanged(bool focused);

        // Scrollbar events
        void OnVerticalScroll(double value);
        void OnHorizontalScroll(double value);

        // Timers & Idle
        void OnTimerTick(int reasonIndex);
        bool OnIdleTick();

    private:
        std::unique_ptr<ScintillaWinUIImpl> m_impl;
    };
}
