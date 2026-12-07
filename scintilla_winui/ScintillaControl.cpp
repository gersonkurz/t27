#include "ScintillaControl.h"
#include "SwapChainRenderer.h"
#include "PerfLog.h"

#include <algorithm>
#include <chrono>
#include <cmath>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.System.h>
#include <winrt/Windows.UI.Core.h>
#include <winrt/Microsoft.UI.h>
#include <winrt/Microsoft.UI.Input.h>
#include <winrt/Microsoft.UI.Xaml.Media.h>

using namespace winrt;
using namespace winrt::Microsoft::UI::Dispatching;
using namespace winrt::Microsoft::UI::Input;
using namespace winrt::Microsoft::UI::Xaml;
using namespace winrt::Microsoft::UI::Xaml::Controls;
using namespace winrt::Microsoft::UI::Xaml::Controls::Primitives;
using namespace winrt::Microsoft::UI::Xaml::Input;
using namespace winrt::Microsoft::UI::Xaml::Media;
using winrt::Windows::System::VirtualKey;

namespace ScintillaWinUI
{
    namespace
    {
        bool IsKeyDownNow(VirtualKey key) noexcept
        {
            const auto state = InputKeyboardSource::GetKeyStateForCurrentThread(key);
            return (state & winrt::Windows::UI::Core::CoreVirtualKeyStates::Down) ==
                   winrt::Windows::UI::Core::CoreVirtualKeyStates::Down;
        }

        Scintilla::Keys MapVirtualKey(VirtualKey vk) noexcept
        {
            switch (vk)
            {
            case VirtualKey::Down: return Scintilla::Keys::Down;
            case VirtualKey::Up: return Scintilla::Keys::Up;
            case VirtualKey::Left: return Scintilla::Keys::Left;
            case VirtualKey::Right: return Scintilla::Keys::Right;
            case VirtualKey::Home: return Scintilla::Keys::Home;
            case VirtualKey::End: return Scintilla::Keys::End;
            case VirtualKey::PageUp: return Scintilla::Keys::Prior;
            case VirtualKey::PageDown: return Scintilla::Keys::Next;
            case VirtualKey::Delete: return Scintilla::Keys::Delete;
            case VirtualKey::Insert: return Scintilla::Keys::Insert;
            case VirtualKey::Escape: return Scintilla::Keys::Escape;
            case VirtualKey::Back: return Scintilla::Keys::Back;
            case VirtualKey::Tab: return Scintilla::Keys::Tab;
            case VirtualKey::Enter: return Scintilla::Keys::Return;
            case VirtualKey::Add: return Scintilla::Keys::Add;
            case VirtualKey::Subtract: return Scintilla::Keys::Subtract;
            case VirtualKey::Divide: return Scintilla::Keys::Divide;
            case VirtualKey::Menu: return Scintilla::Keys::Menu;
            default:
                break;
            }
            const int code = static_cast<int>(vk);
            if ((code >= 'A' && code <= 'Z') || (code >= '0' && code <= '9'))
            {
                return static_cast<Scintilla::Keys>(code);
            }
            if (vk == static_cast<VirtualKey>(VK_OEM_PLUS))
            {
                return Scintilla::Keys::Add;
            }
            if (vk == static_cast<VirtualKey>(VK_OEM_MINUS))
            {
                return Scintilla::Keys::Subtract;
            }
            return static_cast<Scintilla::Keys>(0);
        }

        void ApplyWin32Cursor(Scintilla::Internal::Window::Cursor cursor) noexcept
        {
            LPCWSTR id = IDC_IBEAM;
            switch (cursor)
            {
            case Scintilla::Internal::Window::Cursor::text:
                id = IDC_IBEAM;
                break;
            case Scintilla::Internal::Window::Cursor::arrow:
            case Scintilla::Internal::Window::Cursor::reverseArrow:
                id = IDC_ARROW;
                break;
            case Scintilla::Internal::Window::Cursor::wait:
                id = IDC_WAIT;
                break;
            case Scintilla::Internal::Window::Cursor::horizontal:
                id = IDC_SIZEWE;
                break;
            case Scintilla::Internal::Window::Cursor::vertical:
                id = IDC_SIZENS;
                break;
            case Scintilla::Internal::Window::Cursor::hand:
                id = IDC_HAND;
                break;
            case Scintilla::Internal::Window::Cursor::up:
                id = IDC_UPARROW;
                break;
            default:
                id = IDC_IBEAM;
                break;
            }
            ::SetCursor(::LoadCursorW(nullptr, id));
        }
    }

    std::shared_ptr<ScintillaControl> ScintillaControl::Create()
    {
        auto ctrl = std::shared_ptr<ScintillaControl>(new ScintillaControl());
        ctrl->Initialize();
        return ctrl;
    }

    ScintillaControl::ScintillaControl() = default;

    ScintillaControl::~ScintillaControl() noexcept
    {
        Shutdown();
    }

    void ScintillaControl::Initialize()
    {
        m_dispatcher = DispatcherQueue::GetForCurrentThread();

        // Build XAML tree:
        // Grid
        //   Row 0, Col 0: ContentControl (focusable) -> SwapChainPanel
        //   Row 0, Col 1: ScrollBar (Vertical)
        //   Row 1, Col 0: ScrollBar (Horizontal)
        m_rootGrid = Grid();
        m_rootGrid.HorizontalAlignment(HorizontalAlignment::Stretch);
        m_rootGrid.VerticalAlignment(VerticalAlignment::Stretch);
        m_rootGrid.Background(SolidColorBrush(winrt::Microsoft::UI::Colors::Transparent()));

        ColumnDefinition colMain;
        colMain.Width(GridLengthHelper::FromValueAndType(1.0, GridUnitType::Star));
        ColumnDefinition colVScroll;
        colVScroll.Width(GridLengthHelper::Auto());
        m_rootGrid.ColumnDefinitions().Append(colMain);
        m_rootGrid.ColumnDefinitions().Append(colVScroll);

        RowDefinition rowMain;
        rowMain.Height(GridLengthHelper::FromValueAndType(1.0, GridUnitType::Star));
        RowDefinition rowHScroll;
        rowHScroll.Height(GridLengthHelper::Auto());
        m_rootGrid.RowDefinitions().Append(rowMain);
        m_rootGrid.RowDefinitions().Append(rowHScroll);

        m_swapChainPanel = SwapChainPanel();
        m_swapChainPanel.HorizontalAlignment(HorizontalAlignment::Stretch);
        m_swapChainPanel.VerticalAlignment(VerticalAlignment::Stretch);

        m_focusHost = ContentControl();
        m_focusHost.IsTabStop(true);
        m_focusHost.AllowFocusOnInteraction(true);
        m_focusHost.UseSystemFocusVisuals(false);
        m_focusHost.HorizontalAlignment(HorizontalAlignment::Stretch);
        m_focusHost.VerticalAlignment(VerticalAlignment::Stretch);
        m_focusHost.HorizontalContentAlignment(HorizontalAlignment::Stretch);
        m_focusHost.VerticalContentAlignment(VerticalAlignment::Stretch);
        m_focusHost.Background(SolidColorBrush(winrt::Microsoft::UI::Colors::Transparent()));
        m_focusHost.Content(m_swapChainPanel);
        Grid::SetRow(m_focusHost, 0);
        Grid::SetColumn(m_focusHost, 0);

        m_vScroll = ScrollBar();
        m_vScroll.Orientation(Orientation::Vertical);
        m_vScroll.IndicatorMode(ScrollingIndicatorMode::MouseIndicator);
        m_vScroll.Minimum(0.0);
        m_vScroll.Maximum(0.0);
        m_vScroll.SmallChange(1.0);
        m_vScroll.LargeChange(10.0);
        m_vScroll.IsEnabled(false);
        Grid::SetRow(m_vScroll, 0);
        Grid::SetColumn(m_vScroll, 1);

        m_hScroll = ScrollBar();
        m_hScroll.Orientation(Orientation::Horizontal);
        m_hScroll.IndicatorMode(ScrollingIndicatorMode::MouseIndicator);
        m_hScroll.Minimum(0.0);
        m_hScroll.Maximum(0.0);
        m_hScroll.SmallChange(16.0);
        m_hScroll.LargeChange(80.0);
        m_hScroll.IsEnabled(false);
        Grid::SetRow(m_hScroll, 1);
        Grid::SetColumn(m_hScroll, 0);

        m_rootGrid.Children().Append(m_focusHost);
        m_rootGrid.Children().Append(m_vScroll);
        m_rootGrid.Children().Append(m_hScroll);

        // Attach Direct2D/DXGI renderer to SwapChainPanel
        m_renderer = std::make_unique<Scintilla::Internal::SwapChainRenderer>();
        m_renderer->AttachPanel(winrt::get_unknown(m_swapChainPanel));

        // Create Scintilla backend
        m_host = std::make_unique<Scintilla::Internal::ScintillaWinUIHost>(
            static_cast<Scintilla::Internal::IWinUIControlCallbacks *>(this));

        InitializeImeContext();

        std::weak_ptr<ScintillaControl> weak = shared_from_this();

        // Size & DPI events
        m_swapChainPanel.SizeChanged([weak](winrt::Windows::Foundation::IInspectable const &, SizeChangedEventArgs const &)
        {
            if (auto self = weak.lock())
            {
                self->UpdateSizeAndScale();
            }
        });

        m_swapChainPanel.CompositionScaleChanged([weak](SwapChainPanel const &, winrt::Windows::Foundation::IInspectable const &)
        {
            if (auto self = weak.lock())
            {
                self->UpdateSizeAndScale();
            }
        });

        m_swapChainPanel.Loaded([weak](winrt::Windows::Foundation::IInspectable const &, RoutedEventArgs const &)
        {
            if (auto self = weak.lock())
            {
                self->UpdateSizeAndScale();
            }
        });

        // Pointer events
        m_focusHost.PointerPressed([weak](winrt::Windows::Foundation::IInspectable const &, PointerRoutedEventArgs const &e)
        {
            auto self = weak.lock();
            if (!self || !self->m_host)
            {
                return;
            }
            self->m_focusHost.Focus(FocusState::Pointer);
            const auto pt = e.GetCurrentPoint(self->m_swapChainPanel);
            const auto pos = pt.Position();
            const auto props = pt.Properties();
            const bool rightButton = props.IsRightButtonPressed();
            const unsigned int tsMs = static_cast<unsigned int>(pt.Timestamp() / 1000);
            self->m_capturedPointer = e.Pointer();
            self->m_host->OnPointerPressed(pos.X, pos.Y, tsMs, self->CurrentModifiers(), rightButton);
            if (rightButton)
            {
                self->ShowContextMenu(pos.X, pos.Y);
            }
            e.Handled(true);
        });

        m_focusHost.PointerMoved([weak](winrt::Windows::Foundation::IInspectable const &, PointerRoutedEventArgs const &e)
        {
            auto self = weak.lock();
            if (!self || !self->m_host)
            {
                return;
            }
            const auto pt = e.GetCurrentPoint(self->m_swapChainPanel);
            const auto pos = pt.Position();
            const unsigned int tsMs = static_cast<unsigned int>(pt.Timestamp() / 1000);
            self->m_host->OnPointerMoved(pos.X, pos.Y, tsMs, self->CurrentModifiers());
            ApplyWin32Cursor(self->m_currentCursor);
        });

        m_focusHost.PointerReleased([weak](winrt::Windows::Foundation::IInspectable const &, PointerRoutedEventArgs const &e)
        {
            auto self = weak.lock();
            if (!self || !self->m_host)
            {
                return;
            }
            const auto pt = e.GetCurrentPoint(self->m_swapChainPanel);
            const auto pos = pt.Position();
            const unsigned int tsMs = static_cast<unsigned int>(pt.Timestamp() / 1000);
            self->m_host->OnPointerReleased(pos.X, pos.Y, tsMs, self->CurrentModifiers());
            self->m_capturedPointer = nullptr;
            e.Handled(true);
        });

        m_focusHost.PointerCaptureLost([weak](winrt::Windows::Foundation::IInspectable const &, PointerRoutedEventArgs const &)
        {
            if (auto self = weak.lock())
            {
                self->m_hasPointerCapture = false;
                self->m_capturedPointer = nullptr;
            }
        });

        m_focusHost.PointerWheelChanged([weak](winrt::Windows::Foundation::IInspectable const &, PointerRoutedEventArgs const &e)
        {
            auto self = weak.lock();
            if (!self || !self->m_host)
            {
                return;
            }
            const auto pt = e.GetCurrentPoint(self->m_swapChainPanel);
            const auto props = pt.Properties();
            const int delta = props.MouseWheelDelta();
            const auto mods = self->CurrentModifiers();
            const bool horizontal = props.IsHorizontalMouseWheel() ||
                                    Scintilla::FlagSet(mods, Scintilla::KeyMod::Shift);
            const PerfTimer wt;
            self->m_host->OnPointerWheel(delta, horizontal, mods);
            PerfLogf("WHEEL delta=%d horiz=%d ctrl=%d elapsed=%.3fms",
                delta,
                horizontal ? 1 : 0,
                Scintilla::FlagSet(mods, Scintilla::KeyMod::Ctrl) ? 1 : 0,
                wt.ElapsedMs());
            e.Handled(true);
        });

        // Keyboard & focus events
        m_focusHost.KeyDown([weak](winrt::Windows::Foundation::IInspectable const &, KeyRoutedEventArgs const &e)
        {
            auto self = weak.lock();
            if (!self || !self->m_host)
            {
                return;
            }
            const Scintilla::KeyMod mods = self->CurrentModifiers();
            const Scintilla::Keys sciKey = MapVirtualKey(e.Key());
            if (static_cast<int>(sciKey) != 0)
            {
                // Only send alphanumeric keys to KeyDown when Ctrl or Alt is held;
                // plain typing arrives via CharacterReceived.
                const int raw = static_cast<int>(sciKey);
                const bool isAlphaNum = (raw >= 'A' && raw <= 'Z') || (raw >= '0' && raw <= '9');
                const bool hasCmdMod = Scintilla::FlagSet(mods, Scintilla::KeyMod::Ctrl) ||
                                       Scintilla::FlagSet(mods, Scintilla::KeyMod::Alt);
                if (!isAlphaNum || hasCmdMod)
                {
                    if (self->m_host->OnKeyDown(sciKey, mods))
                    {
                        e.Handled(true);
                    }
                }
            }
        });

        m_focusHost.CharacterReceived([weak](UIElement const &, CharacterReceivedRoutedEventArgs const &e)
        {
            auto self = weak.lock();
            if (!self || !self->m_host)
            {
                return;
            }
            const uint16_t unit = static_cast<uint16_t>(e.Character());
            if (unit >= 0xD800 && unit <= 0xDBFF)
            {
                // High surrogate (e.g., Win+. emoji picker): wait for low surrogate
                self->m_pendingHighSurrogate = unit;
                e.Handled(true);
                return;
            }
            char32_t cp = unit;
            if (unit >= 0xDC00 && unit <= 0xDFFF && self->m_pendingHighSurrogate != 0)
            {
                cp = 0x10000u + ((static_cast<char32_t>(self->m_pendingHighSurrogate - 0xD800u)) << 10) +
                     static_cast<char32_t>(unit - 0xDC00u);
                self->m_pendingHighSurrogate = 0;
            }
            else
            {
                self->m_pendingHighSurrogate = 0;
            }
            if (cp >= 0x20 && cp != 0x7F)
            {
                self->m_host->OnCharacterReceived(cp);
                e.Handled(true);
            }
        });

        m_focusHost.GotFocus([weak](winrt::Windows::Foundation::IInspectable const &, RoutedEventArgs const &)
        {
            if (auto self = weak.lock(); self && self->m_host)
            {
                self->m_host->OnFocusChanged(true);
                if (self->m_editContext)
                {
                    try { self->m_editContext.NotifyFocusEnter(); } catch (...) {}
                }
            }
        });

        m_focusHost.LostFocus([weak](winrt::Windows::Foundation::IInspectable const &, RoutedEventArgs const &)
        {
            if (auto self = weak.lock(); self && self->m_host)
            {
                self->m_pendingHighSurrogate = 0;
                self->m_host->OnFocusChanged(false);
                if (self->m_editContext)
                {
                    try { self->m_editContext.NotifyFocusLeave(); } catch (...) {}
                }
            }
        });

        // ScrollBar events
        m_vScroll.ValueChanged([weak](winrt::Windows::Foundation::IInspectable const &, RangeBaseValueChangedEventArgs const &e)
        {
            if (auto self = weak.lock(); self && self->m_host && !self->m_updatingScrollBars)
            {
                self->m_host->OnVerticalScroll(e.NewValue());
            }
        });

        m_hScroll.ValueChanged([weak](winrt::Windows::Foundation::IInspectable const &, RangeBaseValueChangedEventArgs const &e)
        {
            if (auto self = weak.lock(); self && self->m_host && !self->m_updatingScrollBars)
            {
                self->m_host->OnHorizontalScroll(e.NewValue());
            }
        });
    }

    void ScintillaControl::Shutdown() noexcept
    {
        if (m_isShutdown)
        {
            return;
        }
        m_isShutdown = true;
        m_idleActive = false;
        m_editContext = nullptr;
        for (auto &t : m_timers)
        {
            if (t)
            {
                t.Stop();
                t = nullptr;
            }
        }
        m_host.reset();
        if (m_renderer)
        {
            m_renderer->DetachPanel();
            m_renderer.reset();
        }
    }

    FrameworkElement ScintillaControl::RootElement() const noexcept
    {
        return m_rootGrid;
    }

    Scintilla::ScintillaCall &ScintillaControl::Call() noexcept
    {
        return m_host->Call();
    }

    Scintilla::sptr_t ScintillaControl::Send(Scintilla::Message message, Scintilla::uptr_t wParam, Scintilla::sptr_t lParam)
    {
        return m_host ? m_host->WndProc(message, wParam, lParam) : 0;
    }

    void ScintillaControl::SetNotifyCallback(std::function<void(const Scintilla::NotificationData &)> callback)
    {
        if (m_host)
        {
            m_host->SetNotifyCallback(std::move(callback));
        }
    }

    void ScintillaControl::Focus()
    {
        if (m_focusHost)
        {
            m_focusHost.Focus(FocusState::Programmatic);
        }
    }

    void ScintillaControl::InitializeImeContext() noexcept
    {
        try
        {
            auto manager = winrt::Windows::UI::Text::Core::CoreTextServicesManager::GetForCurrentView();
            if (!manager)
            {
                return;
            }
            m_editContext = manager.CreateEditContext();
            if (!m_editContext)
            {
                return;
            }
            m_editContext.InputPaneDisplayPolicy(winrt::Windows::UI::Text::Core::CoreTextInputPaneDisplayPolicy::Automatic);
            m_editContext.InputScope(winrt::Windows::UI::Text::Core::CoreTextInputScope::Text);

            std::weak_ptr<ScintillaControl> weak = weak_from_this();
            m_editContext.TextUpdating([weak](
                winrt::Windows::UI::Text::Core::CoreTextEditContext const &,
                winrt::Windows::UI::Text::Core::CoreTextTextUpdatingEventArgs const &args)
            {
                auto self = weak.lock();
                if (!self || self->m_isShutdown || !self->m_host)
                {
                    return;
                }
                const std::string utf8 = winrt::to_string(args.Text());
                if (!utf8.empty())
                {
                    self->m_host->Call().ReplaceSel(utf8.c_str());
                }
                args.Result(winrt::Windows::UI::Text::Core::CoreTextTextUpdatingResult::Succeeded);
            });
        }
        catch (...)
        {
            // CoreTextServicesManager::GetForCurrentView() may not be available in unpackaged Win32/WinUI3 windows;
            // CharacterReceived + surrogate-pair handling remains active as fallback.
            m_editContext = nullptr;
        }
    }

    void ScintillaControl::ShowContextMenu(float x, float y)
    {
        if (m_isShutdown || !m_host || !m_swapChainPanel)
        {
            return;
        }
        auto &sci = m_host->Call();
        const bool readOnly = sci.ReadOnly();
        const bool hasSelection = !sci.SelectionEmpty();

        MenuFlyout flyout;
        std::weak_ptr<ScintillaControl> weak = weak_from_this();

        auto addItem = [&](const wchar_t *label, bool enabled, std::function<void(Scintilla::ScintillaCall &)> action)
        {
            MenuFlyoutItem item;
            item.Text(label);
            item.IsEnabled(enabled);
            item.Click([weak, action = std::move(action)](winrt::Windows::Foundation::IInspectable const &, RoutedEventArgs const &)
            {
                if (auto self = weak.lock(); self && !self->m_isShutdown && self->m_host)
                {
                    action(self->m_host->Call());
                }
            });
            flyout.Items().Append(item);
        };

        addItem(L"Undo", !readOnly && sci.CanUndo(), [](auto &s) { s.Undo(); });
        addItem(L"Redo", !readOnly && sci.CanRedo(), [](auto &s) { s.Redo(); });
        flyout.Items().Append(MenuFlyoutSeparator());
        addItem(L"Cut", !readOnly && hasSelection, [](auto &s) { s.Cut(); });
        addItem(L"Copy", hasSelection, [](auto &s) { s.Copy(); });
        addItem(L"Paste", !readOnly && sci.CanPaste(), [](auto &s) { s.Paste(); });
        addItem(L"Delete", !readOnly && hasSelection, [](auto &s) { s.Clear(); });
        flyout.Items().Append(MenuFlyoutSeparator());
        addItem(L"Select All", sci.Length() > 0, [](auto &s) { s.SelectAll(); });

        FlyoutShowOptions opts;
        opts.Position(winrt::Windows::Foundation::Point(x, y));
        flyout.ShowAt(m_swapChainPanel, opts);
    }

    void ScintillaControl::UpdateSizeAndScale()
    {
        if (m_isShutdown || !m_swapChainPanel || !m_host)
        {
            return;
        }
        const float w = static_cast<float>(m_swapChainPanel.ActualWidth());
        const float h = static_cast<float>(m_swapChainPanel.ActualHeight());
        const float sx = std::max(0.25f, m_swapChainPanel.CompositionScaleX());
        const float sy = std::max(0.25f, m_swapChainPanel.CompositionScaleY());
        if (w <= 0.0f || h <= 0.0f)
        {
            return;
        }
        if (m_renderer && m_renderer->Resize(w, h, sx, sy))
        {
            PerfLogf("SIZE_CHANGED dips=%.1fx%.1f scale=%.2fx%.2f", w, h, sx, sy);
            m_host->SetViewportSize(w, h);
            // Paint synchronously right after ResizeBuffers so DWM never composites a cleared backbuffer.
            DoPaint();
        }
    }

    void ScintillaControl::DoPaint()
    {
        m_paintScheduled = false;
        if (m_isShutdown || !m_host || !m_renderer || !m_renderer->IsReady())
        {
            return;
        }
        const PerfTimer totalTimer;
        ID2D1DeviceContext *ctx = m_renderer->BeginDraw();
        if (!ctx)
        {
            return;
        }
        const PerfTimer sciTimer;
        const auto paintedRect = m_host->Paint(ctx);
        const double sciMs = sciTimer.ElapsedMs();
        std::optional<D2D1_RECT_F> dirty;
        if (paintedRect.has_value())
        {
            dirty = D2D1::RectF(
                static_cast<FLOAT>(paintedRect->left),
                static_cast<FLOAT>(paintedRect->top),
                static_cast<FLOAT>(paintedRect->right),
                static_cast<FLOAT>(paintedRect->bottom));
        }
        if (!m_renderer->EndDrawAndPresent(dirty))
        {
            // Device lost & recreated: schedule a full repaint.
            m_host->SetViewportSize(m_renderer->WidthDips(), m_renderer->HeightDips());
            RequestRepaint();
        }
        PerfLogf("PAINT_FRAME sci=%.3fms total=%.3fms", sciMs, totalTimer.ElapsedMs());
    }

    Scintilla::KeyMod ScintillaControl::CurrentModifiers() const noexcept
    {
        Scintilla::KeyMod mods = Scintilla::KeyMod::Norm;
        if (IsKeyDownNow(VirtualKey::Shift))
        {
            mods = mods | Scintilla::KeyMod::Shift;
        }
        if (IsKeyDownNow(VirtualKey::Control))
        {
            mods = mods | Scintilla::KeyMod::Ctrl;
        }
        if (IsKeyDownNow(VirtualKey::Menu))
        {
            mods = mods | Scintilla::KeyMod::Alt;
        }
        return mods;
    }

    // ---- IWinUIControlCallbacks ----

    void ScintillaControl::RequestRepaint() noexcept
    {
        if (m_isShutdown || m_paintScheduled || !m_dispatcher)
        {
            return;
        }
        m_paintScheduled = true;
        std::weak_ptr<ScintillaControl> weak = weak_from_this();
        m_dispatcher.TryEnqueue([weak]()
        {
            if (auto self = weak.lock())
            {
                self->m_paintScheduled = false;
                if (self->m_host && self->m_host->HasPendingPaint())
                {
                    self->DoPaint();
                }
            }
        });
    }

    void ScintillaControl::UpdateScrollBars(const Scintilla::Internal::ScrollBarState &state) noexcept
    {
        if (m_isShutdown || !m_vScroll || !m_hScroll)
        {
            return;
        }
        m_updatingScrollBars = true;

        m_vScroll.Maximum(state.verticalMax);
        m_vScroll.ViewportSize(state.verticalViewport);
        m_vScroll.LargeChange(std::max(1.0, state.verticalViewport - 1.0));
        m_vScroll.Value(state.verticalValue);
        m_vScroll.IsEnabled(state.verticalVisible);

        m_hScroll.Maximum(state.horizontalMax);
        m_hScroll.ViewportSize(state.horizontalViewport);
        m_hScroll.LargeChange(std::max(16.0, state.horizontalViewport));
        m_hScroll.Value(state.horizontalValue);
        m_hScroll.IsEnabled(state.horizontalVisible);

        if (IsPerfLogEnabled())
        {
            PerfLogf("SCROLLBARS vMax=%.1f vPage=%.1f vVal=%.1f vEn=%d hMax=%.1f hPage=%.1f hVal=%.1f hEn=%d",
                state.verticalMax, state.verticalViewport, state.verticalValue, state.verticalVisible ? 1 : 0,
                state.horizontalMax, state.horizontalViewport, state.horizontalValue, state.horizontalVisible ? 1 : 0);
        }
        m_updatingScrollBars = false;
    }

    void ScintillaControl::SetCursor(Scintilla::Internal::Window::Cursor cursor) noexcept
    {
        m_currentCursor = cursor;
        ApplyWin32Cursor(cursor);
    }

    void ScintillaControl::SetPointerCapture(bool capture) noexcept
    {
        if (m_isShutdown || !m_focusHost)
        {
            return;
        }
        if (capture && m_capturedPointer)
        {
            m_hasPointerCapture = m_focusHost.CapturePointer(m_capturedPointer);
        }
        else if (!capture)
        {
            if (m_capturedPointer)
            {
                m_focusHost.ReleasePointerCapture(m_capturedPointer);
            }
            m_hasPointerCapture = false;
        }
    }

    bool ScintillaControl::HasPointerCapture() const noexcept
    {
        return m_hasPointerCapture;
    }

    bool ScintillaControl::IsTimerRunning(int reasonIndex) const noexcept
    {
        if (reasonIndex < 0 || static_cast<size_t>(reasonIndex) >= kTimerCount)
        {
            return false;
        }
        const auto &t = m_timers[static_cast<size_t>(reasonIndex)];
        return t && t.IsRunning();
    }

    void ScintillaControl::StartTimer(int reasonIndex, int millis) noexcept
    {
        if (m_isShutdown || !m_dispatcher || reasonIndex < 0 || static_cast<size_t>(reasonIndex) >= kTimerCount)
        {
            return;
        }
        auto &timer = m_timers[static_cast<size_t>(reasonIndex)];
        if (!timer)
        {
            timer = m_dispatcher.CreateTimer();
            timer.IsRepeating(true);
            std::weak_ptr<ScintillaControl> weak = weak_from_this();
            timer.Tick([weak, reasonIndex](DispatcherQueueTimer const &, winrt::Windows::Foundation::IInspectable const &)
            {
                if (auto self = weak.lock(); self && !self->m_isShutdown && self->m_host)
                {
                    PerfLogf("TIMER_TICK reason=%d", reasonIndex);
                    self->m_host->OnTimerTick(reasonIndex);
                }
            });
        }
        timer.Interval(std::chrono::milliseconds(std::max(1, millis)));
        timer.Start();
    }

    void ScintillaControl::StopTimer(int reasonIndex) noexcept
    {
        if (reasonIndex < 0 || static_cast<size_t>(reasonIndex) >= kTimerCount)
        {
            return;
        }
        if (auto &timer = m_timers[static_cast<size_t>(reasonIndex)])
        {
            timer.Stop();
        }
    }

    void ScintillaControl::SetIdleActive(bool active) noexcept
    {
        m_idleActive = active;
        if (active && !m_idleScheduled)
        {
            ScheduleIdleStep();
        }
    }

    void ScintillaControl::ScheduleIdleStep()
    {
        if (m_isShutdown || !m_idleActive || m_idleScheduled || !m_dispatcher)
        {
            return;
        }
        m_idleScheduled = true;
        std::weak_ptr<ScintillaControl> weak = weak_from_this();
        m_dispatcher.TryEnqueue(DispatcherQueuePriority::Low, [weak]()
        {
            auto self = weak.lock();
            if (!self || self->m_isShutdown || !self->m_host)
            {
                return;
            }
            self->m_idleScheduled = false;
            if (!self->m_idleActive)
            {
                return;
            }
            const bool moreWork = self->m_host->OnIdleTick();
            if (moreWork && self->m_idleActive)
            {
                self->ScheduleIdleStep();
            }
            else
            {
                self->m_idleActive = false;
            }
        });
    }

    int ScintillaControl::GetDpi() const noexcept
    {
        return m_renderer ? m_renderer->Dpi() : USER_DEFAULT_SCREEN_DPI;
    }
}
