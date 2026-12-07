#include "ScintillaWinUI.h"
#include "PlatWinUI.h"
#include "SurfaceWinUI.h"

#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <d2d1_1.h>

#include "ScintillaTypes.h"
#include "ScintillaMessages.h"
#include "ScintillaStructures.h"
#include "ILoader.h"
#include "ILexer.h"

#include "Debugging.h"
#include "Geometry.h"
#include "Platform.h"
#include "CharacterCategoryMap.h"
#include "Position.h"
#include "UniqueString.h"
#include "SplitVector.h"
#include "Partitioning.h"
#include "RunStyles.h"
#include "ContractionState.h"
#include "CellBuffer.h"
#include "CallTip.h"
#include "KeyMap.h"
#include "Indicator.h"
#include "LineMarker.h"
#include "Style.h"
#include "ViewStyle.h"
#include "CharClassify.h"
#include "Decoration.h"
#include "CaseFolder.h"
#include "Document.h"
#include "CaseConvert.h"
#include "UniConversion.h"
#include "Selection.h"
#include "PositionCache.h"
#include "EditModel.h"
#include "MarginView.h"
#include "EditView.h"
#include "Editor.h"
#include "AutoComplete.h"
#include "ScintillaBase.h"

namespace ScintillaWinUI
{
    const char *VersionTag() noexcept
    {
        return "ScintillaWinUiPort 0.1";
    }
}

namespace Scintilla::Internal
{
    namespace
    {
        intptr_t DirectFunction(intptr_t ptr, unsigned int iMessage, uintptr_t wParam, intptr_t lParam, int *pStatus)
        {
            auto *sci = reinterpret_cast<ScintillaBase *>(ptr);
            if (pStatus)
            {
                *pStatus = static_cast<int>(Scintilla::Status::Ok);
            }
            return sci->WndProc(static_cast<Scintilla::Message>(iMessage), wParam, lParam);
        }

        std::string EncodeCodePointUtf8(char32_t cp)
        {
            std::string out;
            if (cp < 0x80)
            {
                out.push_back(static_cast<char>(cp));
            }
            else if (cp < 0x800)
            {
                out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
                out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
            }
            else if (cp < 0x10000)
            {
                out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
                out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
                out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
            }
            else if (cp <= 0x10FFFF)
            {
                out.push_back(static_cast<char>(0xF0 | (cp >> 18)));
                out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
                out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
                out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
            }
            return out;
        }
    }

    class ScintillaWinUIImpl final : public ScintillaBase, public IWinUIWindowHost
    {
    public:
        explicit ScintillaWinUIImpl(IWinUIControlCallbacks *callbacks)
            : m_callbacks(callbacks)
        {
            LoadD2DWinUI();
            wMain = static_cast<IWinUIWindowHost *>(this);
            m_call.SetFnPtr(DirectFunction, reinterpret_cast<intptr_t>(static_cast<ScintillaBase *>(this)));
            Initialise();
        }

        ~ScintillaWinUIImpl() noexcept override
        {
            Finalise();
            wMain = nullptr;
        }

        Scintilla::ScintillaCall &Call() noexcept
        {
            return m_call;
        }

        void SetNotifyCallback(std::function<void(const Scintilla::NotificationData &)> cb)
        {
            m_notifyCallback = std::move(cb);
        }

        void SetViewportSize(float widthDips, float heightDips)
        {
            m_widthDips = std::max(0.0f, widthDips);
            m_heightDips = std::max(0.0f, heightDips);
            ChangeSize();
            InvalidateHostAll();
        }

        bool HasPendingPaint() const noexcept
        {
            return m_dirtyAll || m_dirtyRect.has_value();
        }

        std::optional<PRectangle> PaintToContext(ID2D1DeviceContext *d2dContext)
        {
            if (!d2dContext || m_widthDips <= 0.0f || m_heightDips <= 0.0f)
            {
                return std::nullopt;
            }

            const PRectangle rcClient = GetHostClientRect();
            PRectangle paintRect = rcClient;
            if (!m_dirtyAll && m_dirtyRect.has_value())
            {
                // With FLIP_SEQUENTIAL swap chains, repainting the full viewport (~60 lines)
                // avoids stale backbuffer artifacts while remaining O(viewport).
                paintRect = rcClient;
            }

            m_dirtyAll = false;
            m_dirtyRect.reset();

            auto surface = Surface::Allocate(technology);
            surface->Init(static_cast<SurfaceID>(d2dContext), wMain.GetID());
            surface->SetMode(SurfaceMode(pdoc->dbcsCodePage, bidirectional != Bidirectional::Disabled));

            // Clear backbuffer with default editor background so stale pixels from previous frames
            // can never bleed through on fractional DPI (e.g. 150%) or after zoom changes.
            const ColourRGBA bg = vs.styles[StyleDefault].back;
            d2dContext->Clear(D2D1::ColorF(bg.GetRedComponent(), bg.GetGreenComponent(), bg.GetBlueComponent(), 1.0f));

            // If Scintilla abandons Paint() (e.g. after ZoomIn refreshes style metrics/scrollbars),
            // immediately repaint in the same frame instead of presenting a half-drawn frame.
            for (int attempt = 0; attempt < 2; ++attempt)
            {
                paintState = PaintState::painting;
                Paint(surface.get(), paintRect);
                const bool abandoned = (paintState == PaintState::abandoned);
                paintState = PaintState::notPainting;
                if (!abandoned)
                {
                    break;
                }
                d2dContext->Clear(D2D1::ColorF(bg.GetRedComponent(), bg.GetGreenComponent(), bg.GetBlueComponent(), 1.0f));
            }
            surface->Release();

            return paintRect;
        }

        // ---- Input entry points ----

        void OnPointerPressed(float x, float y, unsigned int timestampMs, Scintilla::KeyMod modifiers, bool rightButton)
        {
            const Point pt(static_cast<XYPOSITION>(x), static_cast<XYPOSITION>(y));
            if (rightButton)
            {
                RightButtonDownWithModifiers(pt, timestampMs, modifiers);
            }
            else
            {
                ButtonDownWithModifiers(pt, timestampMs, modifiers);
            }
        }

        void OnPointerMoved(float x, float y, unsigned int timestampMs, Scintilla::KeyMod modifiers)
        {
            ButtonMoveWithModifiers(Point(static_cast<XYPOSITION>(x), static_cast<XYPOSITION>(y)), timestampMs, modifiers);
        }

        void OnPointerReleased(float x, float y, unsigned int timestampMs, Scintilla::KeyMod modifiers)
        {
            ButtonUpWithModifiers(Point(static_cast<XYPOSITION>(x), static_cast<XYPOSITION>(y)), timestampMs, modifiers);
        }

        void OnPointerWheel(int delta, bool horizontal, Scintilla::KeyMod modifiers)
        {
            if (delta == 0)
            {
                return;
            }
            const bool ctrl = FlagSet(modifiers, Scintilla::KeyMod::Ctrl);
            if (ctrl && !horizontal)
            {
                m_wheelZoomAccum += delta;
                while (m_wheelZoomAccum >= WHEEL_DELTA)
                {
                    m_wheelZoomAccum -= WHEEL_DELTA;
                    KeyCommand(Scintilla::Message::ZoomIn);
                }
                while (m_wheelZoomAccum <= -WHEEL_DELTA)
                {
                    m_wheelZoomAccum += WHEEL_DELTA;
                    KeyCommand(Scintilla::Message::ZoomOut);
                }
                return;
            }

            if (horizontal)
            {
                m_wheelHAccum += delta;
                const int step = static_cast<int>(vs.aveCharWidth * 4.0);
                while (m_wheelHAccum >= WHEEL_DELTA)
                {
                    m_wheelHAccum -= WHEEL_DELTA;
                    HorizontalScrollTo(std::max(0, xOffset + step));
                }
                while (m_wheelHAccum <= -WHEEL_DELTA)
                {
                    m_wheelHAccum += WHEEL_DELTA;
                    HorizontalScrollTo(std::max(0, xOffset - step));
                }
            }
            else
            {
                m_wheelVAccum += delta;
                UINT scrollLines = 3;
                ::SystemParametersInfoW(SPI_GETWHEELSCROLLLINES, 0, &scrollLines, 0);
                const Sci::Line linesPerNotch = static_cast<Sci::Line>(scrollLines == 0 ? 3 : scrollLines);
                while (m_wheelVAccum >= WHEEL_DELTA)
                {
                    m_wheelVAccum -= WHEEL_DELTA;
                    ScrollTo(topLine - linesPerNotch);
                }
                while (m_wheelVAccum <= -WHEEL_DELTA)
                {
                    m_wheelVAccum += WHEEL_DELTA;
                    ScrollTo(topLine + linesPerNotch);
                }
            }
        }

        bool OnKeyDown(Scintilla::Keys key, Scintilla::KeyMod modifiers)
        {
            bool consumed = false;
            KeyDownWithModifiers(key, modifiers, &consumed);
            return consumed;
        }

        void OnCharacterReceived(char32_t codePoint)
        {
            if (codePoint < 0x20 || codePoint == 0x7F)
            {
                return;
            }
            const std::string utf8 = EncodeCodePointUtf8(codePoint);
            if (!utf8.empty())
            {
                InsertCharacter(utf8, Scintilla::CharacterSource::DirectInput);
            }
        }

        void OnFocusChanged(bool focused)
        {
            SetFocusState(focused);
        }

        void OnVerticalScroll(double value)
        {
            const Sci::Line line = std::max<Sci::Line>(0, static_cast<Sci::Line>(std::llround(value)));
            if (line != topLine)
            {
                ScrollTo(line);
            }
        }

        void OnHorizontalScroll(double value)
        {
            const int offset = std::max(0, static_cast<int>(std::lround(value)));
            if (offset != xOffset)
            {
                HorizontalScrollTo(offset);
            }
        }

        void OnTimerTick(int reasonIndex)
        {
            TickFor(static_cast<TickReason>(reasonIndex));
        }

        bool OnIdleTick()
        {
            return Idle();
        }

        // ---- IWinUIWindowHost ----

        PRectangle GetHostClientRect() const noexcept override
        {
            return PRectangle(0, 0, static_cast<XYPOSITION>(m_widthDips), static_cast<XYPOSITION>(m_heightDips));
        }

        PRectangle GetHostPosition() const noexcept override
        {
            return GetHostClientRect();
        }

        int GetHostDpi() const noexcept override
        {
            return m_callbacks ? m_callbacks->GetDpi() : USER_DEFAULT_SCREEN_DPI;
        }

        void InvalidateHostAll() noexcept override
        {
            m_dirtyAll = true;
            m_dirtyRect.reset();
            if (m_callbacks)
            {
                m_callbacks->RequestRepaint();
            }
        }

        void InvalidateHostRect(PRectangle rc) noexcept override
        {
            if (!m_dirtyAll)
            {
                if (m_dirtyRect.has_value())
                {
                    m_dirtyRect->left = std::min(m_dirtyRect->left, rc.left);
                    m_dirtyRect->top = std::min(m_dirtyRect->top, rc.top);
                    m_dirtyRect->right = std::max(m_dirtyRect->right, rc.right);
                    m_dirtyRect->bottom = std::max(m_dirtyRect->bottom, rc.bottom);
                }
                else
                {
                    m_dirtyRect = rc;
                }
            }
            if (m_callbacks)
            {
                m_callbacks->RequestRepaint();
            }
        }

        void SetHostCursor(Window::Cursor cursor) noexcept override
        {
            if (m_callbacks)
            {
                m_callbacks->SetCursor(cursor);
            }
        }

    protected:
        // ---- ScintillaBase / Editor overrides ----

        void Initialise() override
        {
            technology = Scintilla::Technology::DirectWrite;
            view.bufferedDraw = false;
            pdoc->dbcsCodePage = CpUtf8;
        }

        void Finalise() override
        {
            SetIdle(false);
            for (int i = 0; i <= static_cast<int>(TickReason::platform); ++i)
            {
                FineTickerCancel(static_cast<TickReason>(i));
            }
            ScintillaBase::Finalise();
        }

        void PushScrollBars() noexcept
        {
            if (m_callbacks)
            {
                m_callbacks->UpdateScrollBars(m_scrollState);
            }
        }

        void SetVerticalScrollPos() override
        {
            m_scrollState.verticalValue = static_cast<double>(topLine);
            PushScrollBars();
        }

        void SetHorizontalScrollPos() override
        {
            m_scrollState.horizontalValue = static_cast<double>(xOffset);
            PushScrollBars();
        }

        bool ModifyScrollBars(Sci::Line nMax, Sci::Line nPage) override
        {
            const PRectangle rcText = GetTextRectangle();
            const double pageWidth = std::max(1.0, static_cast<double>(rcText.Width()));
            const double hMax = std::max(0.0, static_cast<double>(scrollWidth) - pageWidth);
            const double vPage = std::max(1.0, static_cast<double>(nPage));
            const double vMax = std::max(0.0, static_cast<double>(nMax) - vPage + 1.0);

            ScrollBarState next{};
            next.verticalMax = vMax;
            next.verticalViewport = vPage;
            next.verticalValue = std::clamp(static_cast<double>(topLine), 0.0, vMax);
            next.verticalVisible = verticalScrollBarVisible && (vMax > 0.0);

            next.horizontalMax = hMax;
            next.horizontalViewport = pageWidth;
            next.horizontalValue = std::clamp(static_cast<double>(xOffset), 0.0, hMax);
            next.horizontalVisible = horizontalScrollBarVisible && !Wrapping() && (hMax > 0.0);

            const bool changed =
                next.verticalMax != m_scrollState.verticalMax ||
                next.verticalViewport != m_scrollState.verticalViewport ||
                next.verticalValue != m_scrollState.verticalValue ||
                next.verticalVisible != m_scrollState.verticalVisible ||
                next.horizontalMax != m_scrollState.horizontalMax ||
                next.horizontalViewport != m_scrollState.horizontalViewport ||
                next.horizontalValue != m_scrollState.horizontalValue ||
                next.horizontalVisible != m_scrollState.horizontalVisible;

            m_scrollState = next;
            if (changed)
            {
                PushScrollBars();
            }
            return changed;
        }

        void ScrollText(Sci::Line) override
        {
            InvalidateHostAll();
        }

        void Copy() override
        {
            if (!sel.Empty())
            {
                SelectionText selectedText;
                CopySelectionRange(&selectedText);
                CopyToClipboard(selectedText);
            }
        }

        bool CanPaste() override
        {
            if (!Editor::CanPaste())
            {
                return false;
            }
            return ::IsClipboardFormatAvailable(CF_UNICODETEXT) != FALSE ||
                   ::IsClipboardFormatAvailable(CF_TEXT) != FALSE;
        }

        void Paste() override
        {
            if (!::OpenClipboard(nullptr))
            {
                return;
            }
            std::string utf8;
            if (HANDLE hData = ::GetClipboardData(CF_UNICODETEXT))
            {
                if (const auto *wstr = static_cast<const wchar_t *>(::GlobalLock(hData)))
                {
                    utf8 = UTF8FromWString(wstr);
                    ::GlobalUnlock(hData);
                }
            }
            else if (HANDLE hAnsi = ::GetClipboardData(CF_TEXT))
            {
                if (const auto *astr = static_cast<const char *>(::GlobalLock(hAnsi)))
                {
                    utf8 = astr;
                    ::GlobalUnlock(hAnsi);
                }
            }
            ::CloseClipboard();

            if (!utf8.empty())
            {
                UndoGroup ug(pdoc);
                ClearSelection(multiPasteMode == Scintilla::MultiPaste::Each);
                InsertPasteShape(utf8, PasteShape::stream);
                EnsureCaretVisible();
            }
        }

        void CopyToClipboard(const SelectionText &selectedText) override
        {
            if (!::OpenClipboard(nullptr))
            {
                return;
            }
            ::EmptyClipboard();
            const std::wstring wide = WStringFromUTF8(std::string_view(selectedText.Data(), selectedText.Length()));
            const size_t bytes = (wide.size() + 1) * sizeof(wchar_t);
            if (HGLOBAL hMem = ::GlobalAlloc(GMEM_MOVEABLE, bytes))
            {
                if (void *dst = ::GlobalLock(hMem))
                {
                    std::memcpy(dst, wide.c_str(), bytes);
                    ::GlobalUnlock(hMem);
                    ::SetClipboardData(CF_UNICODETEXT, hMem);
                }
                else
                {
                    ::GlobalFree(hMem);
                }
            }
            ::CloseClipboard();
        }

        void ClaimSelection() override
        {
        }

        void NotifyChange() override
        {
        }

        void NotifyParent(Scintilla::NotificationData scn) override
        {
            if (m_notifyCallback)
            {
                m_notifyCallback(scn);
            }
        }

        void SetMouseCapture(bool on) override
        {
            if (m_callbacks)
            {
                m_callbacks->SetPointerCapture(on);
            }
        }

        bool HaveMouseCapture() override
        {
            return m_callbacks ? m_callbacks->HasPointerCapture() : false;
        }

        bool FineTickerRunning(TickReason reason) override
        {
            return m_callbacks ? m_callbacks->IsTimerRunning(static_cast<int>(reason)) : false;
        }

        void FineTickerStart(TickReason reason, int millis, int) override
        {
            if (m_callbacks)
            {
                m_callbacks->StartTimer(static_cast<int>(reason), millis);
            }
        }

        void FineTickerCancel(TickReason reason) override
        {
            if (m_callbacks)
            {
                m_callbacks->StopTimer(static_cast<int>(reason));
            }
        }

        bool SetIdle(bool on) override
        {
            if (idler.state != on)
            {
                idler.state = on;
                if (m_callbacks)
                {
                    m_callbacks->SetIdleActive(on);
                }
            }
            return idler.state;
        }

        std::string UTF8FromEncoded(std::string_view encoded) const override
        {
            if (IsUnicodeMode() || encoded.empty())
            {
                return std::string(encoded);
            }
            const UINT cp = static_cast<UINT>(pdoc->dbcsCodePage ? pdoc->dbcsCodePage : CP_ACP);
            const int wlen = ::MultiByteToWideChar(cp, 0, encoded.data(), static_cast<int>(encoded.size()), nullptr, 0);
            if (wlen <= 0)
            {
                return std::string(encoded);
            }
            std::wstring wide(static_cast<size_t>(wlen), L'\0');
            ::MultiByteToWideChar(cp, 0, encoded.data(), static_cast<int>(encoded.size()), wide.data(), wlen);
            return UTF8FromWString(wide);
        }

        std::string EncodedFromUTF8(std::string_view utf8) const override
        {
            if (IsUnicodeMode() || utf8.empty())
            {
                return std::string(utf8);
            }
            const std::wstring wide = WStringFromUTF8(utf8);
            const UINT cp = static_cast<UINT>(pdoc->dbcsCodePage ? pdoc->dbcsCodePage : CP_ACP);
            const int len = ::WideCharToMultiByte(cp, 0, wide.data(), static_cast<int>(wide.size()), nullptr, 0, nullptr, nullptr);
            if (len <= 0)
            {
                return std::string(utf8);
            }
            std::string out(static_cast<size_t>(len), '\0');
            ::WideCharToMultiByte(cp, 0, wide.data(), static_cast<int>(wide.size()), out.data(), len, nullptr, nullptr);
            return out;
        }

        void CreateCallTipWindow(PRectangle) override
        {
        }

        void AddToPopUp(const char *, int, bool) override
        {
        }

        Scintilla::sptr_t DefWndProc(Scintilla::Message, Scintilla::uptr_t, Scintilla::sptr_t) override
        {
            return 0;
        }

    private:
        IWinUIControlCallbacks *m_callbacks = nullptr;
        Scintilla::ScintillaCall m_call;
        std::function<void(const Scintilla::NotificationData &)> m_notifyCallback;
        ScrollBarState m_scrollState{};
        float m_widthDips = 0.0f;
        float m_heightDips = 0.0f;
        int m_wheelZoomAccum = 0;
        int m_wheelVAccum = 0;
        int m_wheelHAccum = 0;
        bool m_dirtyAll = true;
        std::optional<PRectangle> m_dirtyRect;
    };

    // ---- ScintillaWinUIHost facade ----

    ScintillaWinUIHost::ScintillaWinUIHost(IWinUIControlCallbacks *callbacks)
        : m_impl(std::make_unique<ScintillaWinUIImpl>(callbacks))
    {
    }

    ScintillaWinUIHost::~ScintillaWinUIHost() noexcept = default;

    Scintilla::ScintillaCall &ScintillaWinUIHost::Call() noexcept
    {
        return m_impl->Call();
    }

    Scintilla::sptr_t ScintillaWinUIHost::WndProc(Scintilla::Message message, Scintilla::uptr_t wParam, Scintilla::sptr_t lParam)
    {
        return m_impl->WndProc(message, wParam, lParam);
    }

    void ScintillaWinUIHost::SetNotifyCallback(std::function<void(const Scintilla::NotificationData &)> callback)
    {
        m_impl->SetNotifyCallback(std::move(callback));
    }

    void ScintillaWinUIHost::SetViewportSize(float widthDips, float heightDips)
    {
        m_impl->SetViewportSize(widthDips, heightDips);
    }

    bool ScintillaWinUIHost::HasPendingPaint() const noexcept
    {
        return m_impl->HasPendingPaint();
    }

    std::optional<PRectangle> ScintillaWinUIHost::Paint(ID2D1DeviceContext *d2dContext)
    {
        return m_impl->PaintToContext(d2dContext);
    }

    void ScintillaWinUIHost::OnPointerPressed(float x, float y, unsigned int timestampMs, Scintilla::KeyMod modifiers, bool rightButton)
    {
        m_impl->OnPointerPressed(x, y, timestampMs, modifiers, rightButton);
    }

    void ScintillaWinUIHost::OnPointerMoved(float x, float y, unsigned int timestampMs, Scintilla::KeyMod modifiers)
    {
        m_impl->OnPointerMoved(x, y, timestampMs, modifiers);
    }

    void ScintillaWinUIHost::OnPointerReleased(float x, float y, unsigned int timestampMs, Scintilla::KeyMod modifiers)
    {
        m_impl->OnPointerReleased(x, y, timestampMs, modifiers);
    }

    void ScintillaWinUIHost::OnPointerWheel(int delta, bool horizontal, Scintilla::KeyMod modifiers)
    {
        m_impl->OnPointerWheel(delta, horizontal, modifiers);
    }

    bool ScintillaWinUIHost::OnKeyDown(Scintilla::Keys key, Scintilla::KeyMod modifiers)
    {
        return m_impl->OnKeyDown(key, modifiers);
    }

    void ScintillaWinUIHost::OnCharacterReceived(char32_t codePoint)
    {
        m_impl->OnCharacterReceived(codePoint);
    }

    void ScintillaWinUIHost::OnFocusChanged(bool focused)
    {
        m_impl->OnFocusChanged(focused);
    }

    void ScintillaWinUIHost::OnVerticalScroll(double value)
    {
        m_impl->OnVerticalScroll(value);
    }

    void ScintillaWinUIHost::OnHorizontalScroll(double value)
    {
        m_impl->OnHorizontalScroll(value);
    }

    void ScintillaWinUIHost::OnTimerTick(int reasonIndex)
    {
        m_impl->OnTimerTick(reasonIndex);
    }

    bool ScintillaWinUIHost::OnIdleTick()
    {
        return m_impl->OnIdleTick();
    }
}
