#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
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
#include <d3d11_1.h>
#include <dwrite_1.h>
#include <dwrite_2.h>
#include <wrl/client.h>

#include "ScintillaTypes.h"
#include "Debugging.h"
#include "Geometry.h"
#include "Platform.h"
#include "XPM.h"
#include "UniConversion.h"
#include "DBCS.h"
#include "PlatWinUI.h"
#include "SurfaceWinUI.h"
#include "PerfLog.h"

using Microsoft::WRL::ComPtr;

namespace Scintilla::Internal
{
    namespace
    {
        ComPtr<ID2D1Factory1> g_d2dFactory;
        ComPtr<IDWriteFactory1> g_dwriteFactory;
        D2D1_DRAW_TEXT_OPTIONS g_drawTextOptions = D2D1_DRAW_TEXT_OPTIONS_NONE;

        constexpr int kDpiDefault = 96;
        constexpr int kPointsPerInch = 72;
        constexpr FLOAT kMitreLimit = 4.0f;

        void InitD2DOnce() noexcept
        {
            const D2D1_FACTORY_OPTIONS options{};
            ::D2D1CreateFactory(
                D2D1_FACTORY_TYPE_MULTI_THREADED,
                __uuidof(ID2D1Factory1),
                &options,
                reinterpret_cast<void **>(g_d2dFactory.ReleaseAndGetAddressOf()));

            ComPtr<IDWriteFactory2> dwrite2;
            if (SUCCEEDED(::DWriteCreateFactory(
                    DWRITE_FACTORY_TYPE_SHARED,
                    __uuidof(IDWriteFactory2),
                    reinterpret_cast<IUnknown **>(dwrite2.GetAddressOf()))))
            {
                dwrite2.As(&g_dwriteFactory);
                g_drawTextOptions = D2D1_DRAW_TEXT_OPTIONS_ENABLE_COLOR_FONT;
            }
            else
            {
                ::DWriteCreateFactory(
                    DWRITE_FACTORY_TYPE_SHARED,
                    __uuidof(IDWriteFactory1),
                    reinterpret_cast<IUnknown **>(g_dwriteFactory.ReleaseAndGetAddressOf()));
            }
        }

        constexpr D2D1_RECT_F RectFromPRect(PRectangle rc) noexcept
        {
            return D2D1::RectF(
                static_cast<FLOAT>(rc.left),
                static_cast<FLOAT>(rc.top),
                static_cast<FLOAT>(rc.right),
                static_cast<FLOAT>(rc.bottom));
        }

        constexpr D2D1_POINT_2F PointFromSci(Point pt) noexcept
        {
            return D2D1::Point2F(static_cast<FLOAT>(pt.x), static_cast<FLOAT>(pt.y));
        }

        constexpr D2D1_COLOR_F ColorFromRGBA(ColourRGBA colour) noexcept
        {
            return D2D1::ColorF(
                colour.GetRedComponent(),
                colour.GetGreenComponent(),
                colour.GetBlueComponent(),
                colour.GetAlphaComponent());
        }

        constexpr D2D1_RECT_F InsetRect(D2D1_RECT_F rect, FLOAT inset) noexcept
        {
            return D2D1::RectF(rect.left + inset, rect.top + inset, rect.right - inset, rect.bottom - inset);
        }

        constexpr D2D1_TEXT_ANTIALIAS_MODE AntialiasModeFromQuality(Scintilla::FontQuality quality) noexcept
        {
            switch (quality & Scintilla::FontQuality::QualityMask)
            {
            case Scintilla::FontQuality::QualityNonAntialiased:
                return D2D1_TEXT_ANTIALIAS_MODE_ALIASED;
            case Scintilla::FontQuality::QualityAntialiased:
                return D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE;
            case Scintilla::FontQuality::QualityLcdOptimized:
                return D2D1_TEXT_ANTIALIAS_MODE_CLEARTYPE;
            default:
                return D2D1_TEXT_ANTIALIAS_MODE_DEFAULT;
            }
        }

        std::wstring DecodeText(std::string_view text, int codePage)
        {
            if (text.empty())
            {
                return {};
            }
            const UINT cp = (codePage == CpUtf8) ? CP_UTF8 : static_cast<UINT>(codePage ? codePage : CP_ACP);
            const int len = ::MultiByteToWideChar(cp, 0, text.data(), static_cast<int>(text.size()), nullptr, 0);
            if (len <= 0)
            {
                return {};
            }
            std::wstring wide(static_cast<size_t>(len), L'\0');
            ::MultiByteToWideChar(cp, 0, text.data(), static_cast<int>(text.size()), wide.data(), len);
            return wide;
        }

        struct FontDirectWrite final : public Font
        {
            ComPtr<IDWriteTextFormat> textFormat;
            Scintilla::FontQuality extraFontFlag = Scintilla::FontQuality::QualityDefault;
            Scintilla::CharacterSet characterSet = Scintilla::CharacterSet::Ansi;
            FLOAT yAscent = 2.0f;
            FLOAT yDescent = 1.0f;
            FLOAT yInternalLeading = 0.0f;
            FLOAT aveCharWidth = 8.0f;
            bool hasAsciiWidths = false;
            FLOAT asciiWidths[128]{};

            explicit FontDirectWrite(const FontParameters &fp)
                : extraFontFlag(fp.extraFontFlag)
                , characterSet(fp.characterSet)
            {
                const ScintillaWinUI::PerfTimer pt;
                LoadD2DWinUI();
                if (!g_dwriteFactory)
                {
                    return;
                }

                const std::wstring face = WStringFromUTF8(fp.faceName ? fp.faceName : "Cascadia Mono");
                const std::wstring locale = WStringFromUTF8(fp.localeName ? fp.localeName : localeNameDefault);
                const FLOAT height = static_cast<FLOAT>(fp.size > 0 ? fp.size : 12.0);
                const DWRITE_FONT_STYLE style = fp.italic ? DWRITE_FONT_STYLE_ITALIC : DWRITE_FONT_STYLE_NORMAL;
                const DWRITE_FONT_WEIGHT weight = std::clamp(
                    static_cast<DWRITE_FONT_WEIGHT>(fp.weight),
                    static_cast<DWRITE_FONT_WEIGHT>(1),
                    static_cast<DWRITE_FONT_WEIGHT>(999));
                const DWRITE_FONT_STRETCH stretch = std::clamp(
                    static_cast<DWRITE_FONT_STRETCH>(fp.stretch),
                    DWRITE_FONT_STRETCH_ULTRA_CONDENSED,
                    DWRITE_FONT_STRETCH_ULTRA_EXPANDED);

                HRESULT hr = g_dwriteFactory->CreateTextFormat(
                    face.c_str(),
                    nullptr,
                    weight,
                    style,
                    stretch,
                    height,
                    locale.c_str(),
                    textFormat.GetAddressOf());
                if (hr == E_INVALIDARG)
                {
                    hr = g_dwriteFactory->CreateTextFormat(
                        face.c_str(),
                        nullptr,
                        weight,
                        style,
                        stretch,
                        height,
                        L"en-us",
                        textFormat.GetAddressOf());
                }
                if (FAILED(hr) || !textFormat)
                {
                    return;
                }

                textFormat->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);

                // Measure all printable ASCII characters (0x20..0x7E) in a single DirectWrite layout call.
                // This gives both exact line metrics and an O(1) lookup table for ASCII MeasureWidths/WidthText.
                constexpr UINT32 kAsciiCount = 95; // 0x20..0x7E
                wchar_t asciiSample[kAsciiCount];
                for (UINT32 i = 0; i < kAsciiCount; ++i)
                {
                    asciiSample[i] = static_cast<wchar_t>(0x20 + i);
                }

                ComPtr<IDWriteTextLayout> layout;
                if (SUCCEEDED(g_dwriteFactory->CreateTextLayout(
                        asciiSample,
                        kAsciiCount,
                        textFormat.Get(),
                        100000.0f,
                        1000.0f,
                        layout.GetAddressOf())) &&
                    layout)
                {
                    DWRITE_LINE_METRICS lineMetrics{};
                    UINT32 lineCount = 0;
                    if (SUCCEEDED(layout->GetLineMetrics(&lineMetrics, 1, &lineCount)) && lineCount > 0)
                    {
                        yAscent = std::max(2.0f, lineMetrics.baseline);
                        yDescent = std::max(1.0f, lineMetrics.height - lineMetrics.baseline);
                        yInternalLeading = std::max(0.0f, lineMetrics.height - height);
                    }

                    DWRITE_CLUSTER_METRICS clusters[kAsciiCount]{};
                    UINT32 clusterCount = 0;
                    if (SUCCEEDED(layout->GetClusterMetrics(clusters, kAsciiCount, &clusterCount)) && clusterCount == kAsciiCount)
                    {
                        for (UINT32 i = 0; i < kAsciiCount; ++i)
                        {
                            asciiWidths[0x20 + i] = clusters[i].width;
                        }
                        aveCharWidth = asciiWidths['X'] > 0.0f ? asciiWidths['X'] : 8.0f;
                        hasAsciiWidths = true;
                    }
                    else
                    {
                        DWRITE_TEXT_METRICS textMetrics{};
                        if (SUCCEEDED(layout->GetMetrics(&textMetrics)) && textMetrics.widthIncludingTrailingWhitespace > 0.0f)
                        {
                            aveCharWidth = textMetrics.widthIncludingTrailingWhitespace / static_cast<FLOAT>(kAsciiCount);
                        }
                    }
                }
                if (ScintillaWinUI::IsPerfLogEnabled())
                {
                    ScintillaWinUI::PerfLogf(
                        "FONT_ALLOC face=\"%s\" size=%.1f wt=%d it=%d ascii=%d elapsed=%.3fms",
                        fp.faceName ? fp.faceName : "",
                        fp.size,
                        static_cast<int>(fp.weight),
                        fp.italic ? 1 : 0,
                        hasAsciiWidths ? 1 : 0,
                        pt.ElapsedMs());
                }
            }

            int EffectiveCodePage(int docCodePage) const noexcept
            {
                if (docCodePage != CpUtf8 && characterSet != Scintilla::CharacterSet::Ansi)
                {
                    return CodePageFromCharSet(characterSet, docCodePage);
                }
                return docCodePage;
            }

            static const FontDirectWrite *Cast(const Font *font)
            {
                const auto *pf = dynamic_cast<const FontDirectWrite *>(font);
                PLATFORM_ASSERT(pf);
                if (!pf)
                {
                    throw std::runtime_error("SurfaceD2DWinUI: invalid Font type");
                }
                return pf;
            }
        };

        class ScreenLineLayoutD2D final : public IScreenLineLayout
        {
            ComPtr<IDWriteTextLayout> layout;
            std::string textUtf8;
            std::vector<size_t> utf16ToUtf8;
            std::vector<UINT32> utf8ToUtf16;

        public:
            explicit ScreenLineLayoutD2D(const IScreenLine *screenLine)
            {
                LoadD2DWinUI();
                if (!screenLine || !g_dwriteFactory)
                {
                    return;
                }

                const std::string_view sv = screenLine->Text();
                textUtf8.assign(sv.data(), sv.size());
                const std::wstring wide = WStringFromUTF8(sv);

                // Build UTF-8 <-> UTF-16 offset maps
                utf8ToUtf16.assign(sv.size() + 1, 0);
                utf16ToUtf8.assign(wide.size() + 1, 0);
                size_t i8 = 0;
                size_t i16 = 0;
                while (i8 < sv.size() && i16 < wide.size())
                {
                    utf8ToUtf16[i8] = static_cast<UINT32>(i16);
                    utf16ToUtf8[i16] = i8;

                    const unsigned char lead = static_cast<unsigned char>(sv[i8]);
                    const size_t len8 = UTF8BytesOfLead[lead];
                    const size_t step8 = (i8 + len8 <= sv.size()) ? len8 : 1;
                    const size_t step16 = (step8 == 4) ? 2 : 1;

                    for (size_t k = 1; k < step8 && i8 + k < sv.size(); ++k)
                    {
                        utf8ToUtf16[i8 + k] = static_cast<UINT32>(i16);
                    }
                    for (size_t k = 1; k < step16 && i16 + k < wide.size(); ++k)
                    {
                        utf16ToUtf8[i16 + k] = i8;
                    }

                    i8 += step8;
                    i16 += step16;
                }
                utf8ToUtf16[sv.size()] = static_cast<UINT32>(wide.size());
                utf16ToUtf8[wide.size()] = sv.size();

                const Font *baseFont = screenLine->FontOfPosition(0);
                if (!baseFont)
                {
                    return;
                }
                const auto *fdw = FontDirectWrite::Cast(baseFont);
                if (!fdw->textFormat)
                {
                    return;
                }

                g_dwriteFactory->CreateTextLayout(
                    wide.c_str(),
                    static_cast<UINT32>(wide.size()),
                    fdw->textFormat.Get(),
                    static_cast<FLOAT>(std::max<XYPOSITION>(screenLine->Width(), 10000.0)),
                    static_cast<FLOAT>(std::max<XYPOSITION>(screenLine->Height(), 1000.0)),
                    layout.GetAddressOf());
            }

            size_t PositionFromX(XYPOSITION xDistance, bool charPosition) override
            {
                if (!layout)
                {
                    return 0;
                }
                BOOL isTrailingHit = FALSE;
                BOOL isInside = FALSE;
                DWRITE_HIT_TEST_METRICS metrics{};
                if (FAILED(layout->HitTestPoint(static_cast<FLOAT>(xDistance), 0.0f, &isTrailingHit, &isInside, &metrics)))
                {
                    return 0;
                }
                UINT32 utf16Pos = metrics.textPosition;
                if (!charPosition && isTrailingHit)
                {
                    utf16Pos += metrics.length;
                }
                if (utf16Pos >= utf16ToUtf8.size())
                {
                    return textUtf8.size();
                }
                return utf16ToUtf8[utf16Pos];
            }

            XYPOSITION XFromPosition(size_t caretPosition) override
            {
                if (!layout || utf8ToUtf16.empty())
                {
                    return 0.0;
                }
                const size_t clamped = std::min(caretPosition, utf8ToUtf16.size() - 1);
                const UINT32 utf16Pos = utf8ToUtf16[clamped];
                FLOAT x = 0.0f;
                FLOAT y = 0.0f;
                DWRITE_HIT_TEST_METRICS metrics{};
                if (FAILED(layout->HitTestTextPosition(utf16Pos, FALSE, &x, &y, &metrics)))
                {
                    return 0.0;
                }
                return static_cast<XYPOSITION>(x);
            }

            std::vector<Interval> FindRangeIntervals(size_t start, size_t end) override
            {
                std::vector<Interval> intervals;
                if (!layout || start >= end || utf8ToUtf16.empty())
                {
                    return intervals;
                }
                const UINT32 u16Start = utf8ToUtf16[std::min(start, utf8ToUtf16.size() - 1)];
                const UINT32 u16End = utf8ToUtf16[std::min(end, utf8ToUtf16.size() - 1)];
                if (u16End <= u16Start)
                {
                    return intervals;
                }
                UINT32 count = 0;
                layout->HitTestTextRange(u16Start, u16End - u16Start, 0.0f, 0.0f, nullptr, 0, &count);
                if (count == 0)
                {
                    return intervals;
                }
                std::vector<DWRITE_HIT_TEST_METRICS> metrics(count);
                if (SUCCEEDED(layout->HitTestTextRange(u16Start, u16End - u16Start, 0.0f, 0.0f, metrics.data(), count, &count)))
                {
                    intervals.reserve(count);
                    for (UINT32 i = 0; i < count; ++i)
                    {
                        intervals.push_back({ metrics[i].left, metrics[i].left + metrics[i].width });
                    }
                }
                return intervals;
            }
        };

        constexpr Scintilla::Supports kSupportsD2D[] = {
            Scintilla::Supports::LineDrawsFinal,
            Scintilla::Supports::FractionalStrokeWidth,
            Scintilla::Supports::TranslucentStroke,
            Scintilla::Supports::PixelModification,
            Scintilla::Supports::ThreadSafeMeasureWidths,
        };

        class SurfaceD2DWinUI final : public Surface
        {
            SurfaceMode mode;
            ComPtr<ID2D1RenderTarget> renderTarget;
            ComPtr<ID2D1BitmapRenderTarget> bitmapRenderTarget;
            ComPtr<ID2D1SolidColorBrush> brush;
            int clipsActive = 0;
            int deviceScaleFactor = 1;
            Scintilla::FontQuality lastFontQuality = Scintilla::FontQuality::QualityMask;

            void Clear() noexcept
            {
                brush.Reset();
                if (renderTarget)
                {
                    while (clipsActive > 0)
                    {
                        renderTarget->PopAxisAlignedClip();
                        --clipsActive;
                    }
                    if (bitmapRenderTarget)
                    {
                        renderTarget->EndDraw();
                    }
                }
                renderTarget.Reset();
                bitmapRenderTarget.Reset();
                lastFontQuality = Scintilla::FontQuality::QualityMask;
            }

            void SetBrushColour(ColourRGBA colour) noexcept
            {
                if (!renderTarget)
                {
                    return;
                }
                const D2D1_COLOR_F c = ColorFromRGBA(colour);
                if (brush)
                {
                    brush->SetColor(c);
                }
                else
                {
                    renderTarget->CreateSolidColorBrush(c, brush.GetAddressOf());
                }
            }

            void ApplyFontQuality(Scintilla::FontQuality quality) noexcept
            {
                if (renderTarget && lastFontQuality != quality)
                {
                    lastFontQuality = quality;
                    renderTarget->SetTextAntialiasMode(AntialiasModeFromQuality(quality));
                }
            }

            ComPtr<ID2D1PathGeometry> BuildGeometry(const Point *pts, size_t npts, D2D1_FIGURE_BEGIN beginType) const noexcept
            {
                if (!g_d2dFactory || !pts || npts == 0)
                {
                    return {};
                }
                ComPtr<ID2D1PathGeometry> geo;
                if (FAILED(g_d2dFactory->CreatePathGeometry(geo.GetAddressOf())))
                {
                    return {};
                }
                ComPtr<ID2D1GeometrySink> sink;
                if (FAILED(geo->Open(sink.GetAddressOf())))
                {
                    return {};
                }
                sink->BeginFigure(PointFromSci(pts[0]), beginType);
                for (size_t i = 1; i < npts; ++i)
                {
                    sink->AddLine(PointFromSci(pts[i]));
                }
                sink->EndFigure(beginType == D2D1_FIGURE_BEGIN_FILLED ? D2D1_FIGURE_END_CLOSED : D2D1_FIGURE_END_OPEN);
                sink->Close();
                return geo;
            }

            void DrawTextInternal(
                PRectangle rc,
                const Font *font_,
                XYPOSITION ybase,
                std::string_view text,
                ColourRGBA fore,
                std::optional<ColourRGBA> back,
                bool clip,
                int codePage)
            {
                if (!renderTarget)
                {
                    return;
                }
                const D2D1_RECT_F rcDraw = RectFromPRect(rc);
                if (back.has_value())
                {
                    SetBrushColour(*back);
                    if (brush)
                    {
                        const auto prevAA = renderTarget->GetAntialiasMode();
                        renderTarget->SetAntialiasMode(D2D1_ANTIALIAS_MODE_ALIASED);
                        renderTarget->FillRectangle(rcDraw, brush.Get());
                        renderTarget->SetAntialiasMode(prevAA);
                    }
                }
                if (text.empty())
                {
                    return;
                }
                if (!back.has_value())
                {
                    // Skip drawing space-only runs in transparent mode
                    bool allSpaces = true;
                    for (const char ch : text)
                    {
                        if (ch != ' ')
                        {
                            allSpaces = false;
                            break;
                        }
                    }
                    if (allSpaces)
                    {
                        return;
                    }
                }
                const auto *fdw = FontDirectWrite::Cast(font_);
                if (!fdw->textFormat)
                {
                    return;
                }

                ApplyFontQuality(fdw->extraFontFlag);
                SetBrushColour(fore);
                if (!brush)
                {
                    return;
                }

                // Fast stack-buffer ASCII conversion to avoid heap allocation on common tokens
                wchar_t stackWide[256];
                std::wstring heapWide;
                const wchar_t *widePtr = nullptr;
                UINT32 wideLen = 0;

                if (text.size() <= std::size(stackWide))
                {
                    bool pureAscii = true;
                    for (size_t i = 0; i < text.size(); ++i)
                    {
                        const unsigned char c = static_cast<unsigned char>(text[i]);
                        if (c >= 0x80)
                        {
                            pureAscii = false;
                            break;
                        }
                        stackWide[i] = static_cast<wchar_t>(c);
                    }
                    if (pureAscii)
                    {
                        widePtr = stackWide;
                        wideLen = static_cast<UINT32>(text.size());
                    }
                }

                if (!widePtr)
                {
                    heapWide = DecodeText(text, codePage);
                    if (heapWide.empty())
                    {
                        return;
                    }
                    widePtr = heapWide.c_str();
                    wideLen = static_cast<UINT32>(heapWide.size());
                }

                D2D1_RECT_F rcText = rcDraw;
                rcText.top = static_cast<FLOAT>(ybase - fdw->yAscent);
                if (rcText.bottom < rcText.top + fdw->yAscent + fdw->yDescent)
                {
                    rcText.bottom = rcText.top + fdw->yAscent + fdw->yDescent;
                }

                D2D1_DRAW_TEXT_OPTIONS opts = g_drawTextOptions;
                if (clip)
                {
                    opts = static_cast<D2D1_DRAW_TEXT_OPTIONS>(opts | D2D1_DRAW_TEXT_OPTIONS_CLIP);
                }

                renderTarget->DrawText(
                    widePtr,
                    wideLen,
                    fdw->textFormat.Get(),
                    rcText,
                    brush.Get(),
                    opts);
            }

            void MeasureWidthsInternal(const Font *font_, std::string_view text, XYPOSITION *positions, int codePage)
            {
                if (text.empty())
                {
                    return;
                }
                const auto *fdw = FontDirectWrite::Cast(font_);

                // Fast path: printable ASCII with cached DirectWrite per-character advances
                if (fdw->hasAsciiWidths)
                {
                    bool allPrintableAscii = true;
                    XYPOSITION x = 0.0;
                    for (size_t i = 0; i < text.size(); ++i)
                    {
                        const unsigned char c = static_cast<unsigned char>(text[i]);
                        if (c < 0x20 || c > 0x7E)
                        {
                            allPrintableAscii = false;
                            break;
                        }
                        x += static_cast<XYPOSITION>(fdw->asciiWidths[c]);
                        positions[i] = x;
                    }
                    if (allPrintableAscii)
                    {
                        return;
                    }
                }

                if (!fdw->textFormat || !g_dwriteFactory)
                {
                    for (size_t i = 0; i < text.size(); ++i)
                    {
                        positions[i] = static_cast<XYPOSITION>((i + 1) * fdw->aveCharWidth);
                    }
                    return;
                }

                const std::wstring wide = DecodeText(text, codePage);
                if (wide.empty())
                {
                    for (size_t i = 0; i < text.size(); ++i)
                    {
                        positions[i] = 0.0;
                    }
                    return;
                }

                ComPtr<IDWriteTextLayout> layout;
                if (FAILED(g_dwriteFactory->CreateTextLayout(
                        wide.c_str(),
                        static_cast<UINT32>(wide.size()),
                        fdw->textFormat.Get(),
                        100000.0f,
                        1000.0f,
                        layout.GetAddressOf())) ||
                    !layout)
                {
                    for (size_t i = 0; i < text.size(); ++i)
                    {
                        positions[i] = static_cast<XYPOSITION>((i + 1) * fdw->aveCharWidth);
                    }
                    return;
                }

                UINT32 clusterCount = 0;
                layout->GetClusterMetrics(nullptr, 0, &clusterCount);
                std::vector<DWRITE_CLUSTER_METRICS> clusters(clusterCount);
                if (clusterCount > 0 && SUCCEEDED(layout->GetClusterMetrics(clusters.data(), clusterCount, &clusterCount)))
                {
                    if (codePage == CpUtf8)
                    {
                        size_t bytePos = 0;
                        XYPOSITION x = 0.0;
                        size_t u16Pos = 0;
                        for (UINT32 c = 0; c < clusterCount && bytePos < text.size(); ++c)
                        {
                            const UINT16 len16 = clusters[c].length;
                            x += static_cast<XYPOSITION>(clusters[c].width);

                            // Advance bytePos across len16 UTF-16 code units
                            UINT16 consumed16 = 0;
                            while (consumed16 < len16 && bytePos < text.size())
                            {
                                const unsigned char lead = static_cast<unsigned char>(text[bytePos]);
                                const size_t bytes = UTF8BytesOfLead[lead];
                                const size_t stepBytes = (bytePos + bytes <= text.size()) ? bytes : 1;
                                const UINT16 step16 = (stepBytes == 4) ? 2 : 1;
                                for (size_t b = 0; b < stepBytes && bytePos + b < text.size(); ++b)
                                {
                                    positions[bytePos + b] = x;
                                }
                                bytePos += stepBytes;
                                consumed16 += step16;
                            }
                            u16Pos += len16;
                        }
                        while (bytePos < text.size())
                        {
                            positions[bytePos++] = x;
                        }
                    }
                    else
                    {
                        // Single-byte or DBCS code page: distribute evenly per UTF-16 cluster
                        size_t bytePos = 0;
                        XYPOSITION x = 0.0;
                        for (UINT32 c = 0; c < clusterCount && bytePos < text.size(); ++c)
                        {
                            x += static_cast<XYPOSITION>(clusters[c].width);
                            const size_t step = (IsDBCSCodePage(codePage) && bytePos + 1 < text.size() &&
                                                 ::IsDBCSLeadByteEx(static_cast<UINT>(codePage), static_cast<BYTE>(text[bytePos])))
                                                    ? 2
                                                    : 1;
                            for (size_t b = 0; b < step && bytePos + b < text.size(); ++b)
                            {
                                positions[bytePos + b] = x;
                            }
                            bytePos += step;
                        }
                        while (bytePos < text.size())
                        {
                            positions[bytePos++] = x;
                        }
                    }
                }
                else
                {
                    DWRITE_TEXT_METRICS metrics{};
                    layout->GetMetrics(&metrics);
                    const XYPOSITION step = metrics.widthIncludingTrailingWhitespace / static_cast<XYPOSITION>(text.size());
                    for (size_t i = 0; i < text.size(); ++i)
                    {
                        positions[i] = step * static_cast<XYPOSITION>(i + 1);
                    }
                }
            }

            XYPOSITION WidthTextInternal(const Font *font_, std::string_view text, int codePage)
            {
                if (text.empty())
                {
                    return 0.0;
                }
                const auto *fdw = FontDirectWrite::Cast(font_);
                if (fdw->hasAsciiWidths)
                {
                    bool allPrintableAscii = true;
                    XYPOSITION total = 0.0;
                    for (const char ch : text)
                    {
                        const unsigned char c = static_cast<unsigned char>(ch);
                        if (c < 0x20 || c > 0x7E)
                        {
                            allPrintableAscii = false;
                            break;
                        }
                        total += static_cast<XYPOSITION>(fdw->asciiWidths[c]);
                    }
                    if (allPrintableAscii)
                    {
                        return total;
                    }
                }
                if (!fdw->textFormat || !g_dwriteFactory)
                {
                    return static_cast<XYPOSITION>(text.size()) * fdw->aveCharWidth;
                }
                const std::wstring wide = DecodeText(text, codePage);
                if (wide.empty())
                {
                    return 0.0;
                }
                ComPtr<IDWriteTextLayout> layout;
                if (SUCCEEDED(g_dwriteFactory->CreateTextLayout(
                        wide.c_str(),
                        static_cast<UINT32>(wide.size()),
                        fdw->textFormat.Get(),
                        100000.0f,
                        1000.0f,
                        layout.GetAddressOf())) &&
                    layout)
                {
                    DWRITE_TEXT_METRICS metrics{};
                    if (SUCCEEDED(layout->GetMetrics(&metrics)))
                    {
                        return static_cast<XYPOSITION>(metrics.widthIncludingTrailingWhitespace);
                    }
                }
                return static_cast<XYPOSITION>(wide.size()) * fdw->aveCharWidth;
            }

        public:
            SurfaceD2DWinUI() noexcept = default;

            SurfaceD2DWinUI(ID2D1RenderTarget *compatibleTarget, int width, int height, SurfaceMode mode_) noexcept
                : mode(mode_)
            {
                if (compatibleTarget && width > 0 && height > 0)
                {
                    const D2D1_SIZE_F desiredSize = D2D1::SizeF(static_cast<FLOAT>(width), static_cast<FLOAT>(height));
                    if (SUCCEEDED(compatibleTarget->CreateCompatibleRenderTarget(desiredSize, bitmapRenderTarget.GetAddressOf())) &&
                        bitmapRenderTarget)
                    {
                        renderTarget = bitmapRenderTarget;
                        renderTarget->BeginDraw();
                    }
                }
            }

            ~SurfaceD2DWinUI() noexcept override
            {
                Clear();
            }

            void Init(WindowID wid) override
            {
                Release();
                const int dpi = DpiForWindowID(wid);
                deviceScaleFactor = std::max(1, static_cast<int>(std::lround(static_cast<double>(dpi) / kDpiDefault)));
            }

            void Init(SurfaceID sid, WindowID wid) override
            {
                Release();
                const int dpi = DpiForWindowID(wid);
                deviceScaleFactor = std::max(1, static_cast<int>(std::lround(static_cast<double>(dpi) / kDpiDefault)));
                renderTarget = static_cast<ID2D1RenderTarget *>(sid);
            }

            std::unique_ptr<Surface> AllocatePixMap(int width, int height) override
            {
                return std::make_unique<SurfaceD2DWinUI>(renderTarget.Get(), width, height, mode);
            }

            void SetMode(SurfaceMode mode_) override
            {
                mode = mode_;
            }

            void Release() noexcept override
            {
                Clear();
            }

            int SupportsFeature(Scintilla::Supports feature) noexcept override
            {
                for (const auto f : kSupportsD2D)
                {
                    if (f == feature)
                    {
                        return 1;
                    }
                }
                return 0;
            }

            bool Initialised() override
            {
                return renderTarget != nullptr;
            }

            int LogPixelsY() override
            {
                // All coordinates in WinUI SwapChainPanel are in DIPs (96 DPI logical units).
                // The ID2D1DeviceContext applies the physical DPI scale automatically.
                return kDpiDefault;
            }

            int PixelDivisions() override
            {
                return deviceScaleFactor;
            }

            int DeviceHeightFont(int points) override
            {
                return ::MulDiv(points, LogPixelsY(), kPointsPerInch);
            }

            void LineDraw(Point start, Point end, Stroke stroke) override
            {
                if (!renderTarget)
                {
                    return;
                }
                SetBrushColour(stroke.colour);
                if (!brush)
                {
                    return;
                }
                D2D1_STROKE_STYLE_PROPERTIES props{};
                props.startCap = D2D1_CAP_STYLE_SQUARE;
                props.endCap = D2D1_CAP_STYLE_SQUARE;
                props.dashCap = D2D1_CAP_STYLE_FLAT;
                props.lineJoin = D2D1_LINE_JOIN_MITER;
                props.miterLimit = kMitreLimit;
                props.dashStyle = D2D1_DASH_STYLE_SOLID;

                ComPtr<ID2D1StrokeStyle> style;
                if (g_d2dFactory && SUCCEEDED(g_d2dFactory->CreateStrokeStyle(props, nullptr, 0, style.GetAddressOf())))
                {
                    renderTarget->DrawLine(PointFromSci(start), PointFromSci(end), brush.Get(), stroke.WidthF(), style.Get());
                }
                else
                {
                    renderTarget->DrawLine(PointFromSci(start), PointFromSci(end), brush.Get(), stroke.WidthF());
                }
            }

            void PolyLine(const Point *pts, size_t npts, Stroke stroke) override
            {
                if (!renderTarget || !pts || npts < 2)
                {
                    return;
                }
                SetBrushColour(stroke.colour);
                if (!brush)
                {
                    return;
                }
                if (const auto geo = BuildGeometry(pts, npts, D2D1_FIGURE_BEGIN_HOLLOW))
                {
                    renderTarget->DrawGeometry(geo.Get(), brush.Get(), stroke.WidthF());
                }
            }

            void Polygon(const Point *pts, size_t npts, FillStroke fillStroke) override
            {
                if (!renderTarget || !pts || npts < 2)
                {
                    return;
                }
                if (const auto geo = BuildGeometry(pts, npts, D2D1_FIGURE_BEGIN_FILLED))
                {
                    SetBrushColour(fillStroke.fill.colour);
                    if (brush)
                    {
                        renderTarget->FillGeometry(geo.Get(), brush.Get());
                    }
                    SetBrushColour(fillStroke.stroke.colour);
                    if (brush)
                    {
                        renderTarget->DrawGeometry(geo.Get(), brush.Get(), fillStroke.stroke.WidthF());
                    }
                }
            }

            void RectangleDraw(PRectangle rc, FillStroke fillStroke) override
            {
                if (!renderTarget)
                {
                    return;
                }
                const D2D1_RECT_F rect = InsetRect(RectFromPRect(rc), fillStroke.stroke.WidthF() / 2.0f);
                SetBrushColour(fillStroke.fill.colour);
                if (brush)
                {
                    renderTarget->FillRectangle(rect, brush.Get());
                }
                SetBrushColour(fillStroke.stroke.colour);
                if (brush)
                {
                    renderTarget->DrawRectangle(rect, brush.Get(), fillStroke.stroke.WidthF());
                }
            }

            void RectangleFrame(PRectangle rc, Stroke stroke) override
            {
                if (!renderTarget)
                {
                    return;
                }
                const D2D1_RECT_F rect = InsetRect(RectFromPRect(rc), stroke.WidthF() / 2.0f);
                SetBrushColour(stroke.colour);
                if (brush)
                {
                    renderTarget->DrawRectangle(rect, brush.Get(), stroke.WidthF());
                }
            }

            void FillRectangle(PRectangle rc, Fill fill) override
            {
                if (!renderTarget)
                {
                    return;
                }
                SetBrushColour(fill.colour);
                if (brush)
                {
                    renderTarget->FillRectangle(RectFromPRect(rc), brush.Get());
                }
            }

            void FillRectangleAligned(PRectangle rc, Fill fill) override
            {
                FillRectangle(PixelAlign(rc, PixelDivisions()), fill);
            }

            void FillRectangle(PRectangle rc, Surface &surfacePattern) override
            {
                if (!renderTarget)
                {
                    return;
                }
                auto *pat = dynamic_cast<SurfaceD2DWinUI *>(&surfacePattern);
                if (!pat || !pat->bitmapRenderTarget)
                {
                    return;
                }
                ComPtr<ID2D1Bitmap> bmp;
                if (SUCCEEDED(pat->bitmapRenderTarget->GetBitmap(bmp.GetAddressOf())) && bmp)
                {
                    const D2D1_BITMAP_BRUSH_PROPERTIES props = D2D1::BitmapBrushProperties(
                        D2D1_EXTEND_MODE_WRAP,
                        D2D1_EXTEND_MODE_WRAP,
                        D2D1_BITMAP_INTERPOLATION_MODE_NEAREST_NEIGHBOR);
                    ComPtr<ID2D1BitmapBrush> bitmapBrush;
                    if (SUCCEEDED(renderTarget->CreateBitmapBrush(bmp.Get(), props, bitmapBrush.GetAddressOf())) && bitmapBrush)
                    {
                        renderTarget->FillRectangle(RectFromPRect(rc), bitmapBrush.Get());
                    }
                }
            }

            void RoundedRectangle(PRectangle rc, FillStroke fillStroke) override
            {
                if (!renderTarget)
                {
                    return;
                }
                const FLOAT half = fillStroke.stroke.WidthF() / 2.0f;
                const D2D1_ROUNDED_RECT rrect = D2D1::RoundedRect(InsetRect(RectFromPRect(rc), half), 3.0f, 3.0f);
                SetBrushColour(fillStroke.fill.colour);
                if (brush)
                {
                    renderTarget->FillRoundedRectangle(rrect, brush.Get());
                }
                SetBrushColour(fillStroke.stroke.colour);
                if (brush)
                {
                    renderTarget->DrawRoundedRectangle(rrect, brush.Get(), fillStroke.stroke.WidthF());
                }
            }

            void AlphaRectangle(PRectangle rc, XYPOSITION cornerSize, FillStroke fillStroke) override
            {
                if (!renderTarget)
                {
                    return;
                }
                const FLOAT half = fillStroke.stroke.WidthF() / 2.0f;
                const D2D1_RECT_F rect = InsetRect(RectFromPRect(rc), half);
                const D2D1_ROUNDED_RECT rrect = D2D1::RoundedRect(
                    rect,
                    static_cast<FLOAT>(cornerSize),
                    static_cast<FLOAT>(cornerSize));
                SetBrushColour(fillStroke.fill.colour);
                if (brush)
                {
                    renderTarget->FillRoundedRectangle(rrect, brush.Get());
                }
                SetBrushColour(fillStroke.stroke.colour);
                if (brush)
                {
                    renderTarget->DrawRoundedRectangle(rrect, brush.Get(), fillStroke.stroke.WidthF());
                }
            }

            void GradientRectangle(PRectangle rc, const std::vector<ColourStop> &stops, GradientOptions options) override
            {
                if (!renderTarget || stops.empty())
                {
                    return;
                }
                std::vector<D2D1_GRADIENT_STOP> d2dStops;
                d2dStops.reserve(stops.size());
                for (const auto &s : stops)
                {
                    d2dStops.push_back({ static_cast<FLOAT>(s.position), ColorFromRGBA(s.colour) });
                }
                ComPtr<ID2D1GradientStopCollection> stopCollection;
                if (FAILED(renderTarget->CreateGradientStopCollection(
                        d2dStops.data(),
                        static_cast<UINT32>(d2dStops.size()),
                        stopCollection.GetAddressOf())))
                {
                    return;
                }
                const D2D1_RECT_F rect = RectFromPRect(rc);
                const D2D1_LINEAR_GRADIENT_BRUSH_PROPERTIES props =
                    (options == GradientOptions::leftToRight)
                        ? D2D1::LinearGradientBrushProperties(D2D1::Point2F(rect.left, rect.top), D2D1::Point2F(rect.right, rect.top))
                        : D2D1::LinearGradientBrushProperties(D2D1::Point2F(rect.left, rect.top), D2D1::Point2F(rect.left, rect.bottom));
                ComPtr<ID2D1LinearGradientBrush> gradBrush;
                if (SUCCEEDED(renderTarget->CreateLinearGradientBrush(props, stopCollection.Get(), gradBrush.GetAddressOf())))
                {
                    renderTarget->FillRectangle(rect, gradBrush.Get());
                }
            }

            void DrawRGBAImage(PRectangle rc, int width, int height, const unsigned char *pixelsImage) override
            {
                if (!renderTarget || !pixelsImage || width <= 0 || height <= 0)
                {
                    return;
                }
                // Scintilla passes straight RGBA; Direct2D expects premultiplied BGRA.
                std::vector<uint8_t> bgra(static_cast<size_t>(width) * static_cast<size_t>(height) * 4);
                for (size_t i = 0; i < bgra.size(); i += 4)
                {
                    const uint8_t r = pixelsImage[i + 0];
                    const uint8_t g = pixelsImage[i + 1];
                    const uint8_t b = pixelsImage[i + 2];
                    const uint8_t a = pixelsImage[i + 3];
                    bgra[i + 0] = static_cast<uint8_t>((b * a) / 255);
                    bgra[i + 1] = static_cast<uint8_t>((g * a) / 255);
                    bgra[i + 2] = static_cast<uint8_t>((r * a) / 255);
                    bgra[i + 3] = a;
                }
                const D2D1_BITMAP_PROPERTIES props = D2D1::BitmapProperties(
                    D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));
                ComPtr<ID2D1Bitmap> bmp;
                if (SUCCEEDED(renderTarget->CreateBitmap(
                        D2D1::SizeU(static_cast<UINT32>(width), static_cast<UINT32>(height)),
                        bgra.data(),
                        static_cast<UINT32>(width * 4),
                        props,
                        bmp.GetAddressOf())) &&
                    bmp)
                {
                    renderTarget->DrawBitmap(bmp.Get(), RectFromPRect(rc));
                }
            }

            void Ellipse(PRectangle rc, FillStroke fillStroke) override
            {
                if (!renderTarget)
                {
                    return;
                }
                const D2D1_POINT_2F center = D2D1::Point2F(
                    static_cast<FLOAT>((rc.left + rc.right) / 2.0),
                    static_cast<FLOAT>((rc.top + rc.bottom) / 2.0));
                const FLOAT rx = static_cast<FLOAT>(rc.Width() / 2.0) - fillStroke.stroke.WidthF() / 2.0f;
                const FLOAT ry = static_cast<FLOAT>(rc.Height() / 2.0) - fillStroke.stroke.WidthF() / 2.0f;
                const D2D1_ELLIPSE ellipse = D2D1::Ellipse(center, std::max(0.0f, rx), std::max(0.0f, ry));
                SetBrushColour(fillStroke.fill.colour);
                if (brush)
                {
                    renderTarget->FillEllipse(ellipse, brush.Get());
                }
                SetBrushColour(fillStroke.stroke.colour);
                if (brush)
                {
                    renderTarget->DrawEllipse(ellipse, brush.Get(), fillStroke.stroke.WidthF());
                }
            }

            void Stadium(PRectangle rc, FillStroke fillStroke, Ends) override
            {
                const XYPOSITION radius = rc.Height() / 2.0;
                AlphaRectangle(rc, radius, fillStroke);
            }

            void Copy(PRectangle rc, Point from, Surface &surfaceSource) override
            {
                if (!renderTarget)
                {
                    return;
                }
                auto *src = dynamic_cast<SurfaceD2DWinUI *>(&surfaceSource);
                if (!src || !src->bitmapRenderTarget)
                {
                    return;
                }
                ComPtr<ID2D1Bitmap> bmp;
                if (SUCCEEDED(src->bitmapRenderTarget->GetBitmap(bmp.GetAddressOf())) && bmp)
                {
                    const D2D1_RECT_F dest = RectFromPRect(rc);
                    const D2D1_RECT_F srcRect = D2D1::RectF(
                        static_cast<FLOAT>(from.x),
                        static_cast<FLOAT>(from.y),
                        static_cast<FLOAT>(from.x + rc.Width()),
                        static_cast<FLOAT>(from.y + rc.Height()));
                    renderTarget->DrawBitmap(bmp.Get(), dest, 1.0f, D2D1_BITMAP_INTERPOLATION_MODE_NEAREST_NEIGHBOR, srcRect);
                }
            }

            std::unique_ptr<IScreenLineLayout> Layout(const IScreenLine *screenLine) override
            {
                return std::make_unique<ScreenLineLayoutD2D>(screenLine);
            }

            void DrawTextNoClip(PRectangle rc, const Font *font_, XYPOSITION ybase, std::string_view text, ColourRGBA fore, ColourRGBA back) override
            {
                const int cp = FontDirectWrite::Cast(font_)->EffectiveCodePage(mode.codePage);
                DrawTextInternal(rc, font_, ybase, text, fore, back, false, cp);
            }

            void DrawTextClipped(PRectangle rc, const Font *font_, XYPOSITION ybase, std::string_view text, ColourRGBA fore, ColourRGBA back) override
            {
                const int cp = FontDirectWrite::Cast(font_)->EffectiveCodePage(mode.codePage);
                DrawTextInternal(rc, font_, ybase, text, fore, back, true, cp);
            }

            void DrawTextTransparent(PRectangle rc, const Font *font_, XYPOSITION ybase, std::string_view text, ColourRGBA fore) override
            {
                const int cp = FontDirectWrite::Cast(font_)->EffectiveCodePage(mode.codePage);
                DrawTextInternal(rc, font_, ybase, text, fore, std::nullopt, false, cp);
            }

            void MeasureWidths(const Font *font_, std::string_view text, XYPOSITION *positions) override
            {
                const int cp = FontDirectWrite::Cast(font_)->EffectiveCodePage(mode.codePage);
                MeasureWidthsInternal(font_, text, positions, cp);
            }

            XYPOSITION WidthText(const Font *font_, std::string_view text) override
            {
                const int cp = FontDirectWrite::Cast(font_)->EffectiveCodePage(mode.codePage);
                return WidthTextInternal(font_, text, cp);
            }

            void DrawTextNoClipUTF8(PRectangle rc, const Font *font_, XYPOSITION ybase, std::string_view text, ColourRGBA fore, ColourRGBA back) override
            {
                DrawTextInternal(rc, font_, ybase, text, fore, back, false, CpUtf8);
            }

            void DrawTextClippedUTF8(PRectangle rc, const Font *font_, XYPOSITION ybase, std::string_view text, ColourRGBA fore, ColourRGBA back) override
            {
                DrawTextInternal(rc, font_, ybase, text, fore, back, true, CpUtf8);
            }

            void DrawTextTransparentUTF8(PRectangle rc, const Font *font_, XYPOSITION ybase, std::string_view text, ColourRGBA fore) override
            {
                DrawTextInternal(rc, font_, ybase, text, fore, std::nullopt, false, CpUtf8);
            }

            void MeasureWidthsUTF8(const Font *font_, std::string_view text, XYPOSITION *positions) override
            {
                MeasureWidthsInternal(font_, text, positions, CpUtf8);
            }

            XYPOSITION WidthTextUTF8(const Font *font_, std::string_view text) override
            {
                return WidthTextInternal(font_, text, CpUtf8);
            }

            XYPOSITION Ascent(const Font *font_) override
            {
                return static_cast<XYPOSITION>(FontDirectWrite::Cast(font_)->yAscent);
            }

            XYPOSITION Descent(const Font *font_) override
            {
                return static_cast<XYPOSITION>(FontDirectWrite::Cast(font_)->yDescent);
            }

            XYPOSITION InternalLeading(const Font *font_) override
            {
                return static_cast<XYPOSITION>(FontDirectWrite::Cast(font_)->yInternalLeading);
            }

            XYPOSITION Height(const Font *font_) override
            {
                const auto *f = FontDirectWrite::Cast(font_);
                return static_cast<XYPOSITION>(f->yAscent + f->yDescent);
            }

            XYPOSITION AverageCharWidth(const Font *font_) override
            {
                return static_cast<XYPOSITION>(FontDirectWrite::Cast(font_)->aveCharWidth);
            }

            void SetClip(PRectangle rc) override
            {
                if (renderTarget)
                {
                    renderTarget->PushAxisAlignedClip(RectFromPRect(rc), D2D1_ANTIALIAS_MODE_ALIASED);
                    ++clipsActive;
                }
            }

            void PopClip() override
            {
                if (renderTarget && clipsActive > 0)
                {
                    renderTarget->PopAxisAlignedClip();
                    --clipsActive;
                }
            }

            void FlushCachedState() override
            {
            }

            void FlushDrawing() override
            {
                if (renderTarget)
                {
                    renderTarget->Flush();
                }
            }
        };
    }

    bool LoadD2DWinUI() noexcept
    {
        static std::once_flag once;
        std::call_once(once, InitD2DOnce);
        return g_d2dFactory && g_dwriteFactory;
    }

    ID2D1Factory1 *GetD2DFactoryWinUI() noexcept
    {
        LoadD2DWinUI();
        return g_d2dFactory.Get();
    }

    IDWriteFactory1 *GetDWriteFactoryWinUI() noexcept
    {
        LoadD2DWinUI();
        return g_dwriteFactory.Get();
    }

    HRESULT CreateD3D11DeviceWinUI(ComPtr<ID3D11Device1> &device) noexcept
    {
        device.Reset();
        const D3D_FEATURE_LEVEL featureLevels[] = {
            D3D_FEATURE_LEVEL_11_1,
            D3D_FEATURE_LEVEL_11_0,
            D3D_FEATURE_LEVEL_10_1,
            D3D_FEATURE_LEVEL_10_0,
            D3D_FEATURE_LEVEL_9_3,
            D3D_FEATURE_LEVEL_9_2,
            D3D_FEATURE_LEVEL_9_1,
        };

        ComPtr<ID3D11Device> baseDevice;
        HRESULT hr = E_FAIL;
        for (const D3D_DRIVER_TYPE driverType : { D3D_DRIVER_TYPE_HARDWARE, D3D_DRIVER_TYPE_WARP })
        {
            hr = ::D3D11CreateDevice(
                nullptr,
                driverType,
                nullptr,
                D3D11_CREATE_DEVICE_BGRA_SUPPORT,
                featureLevels,
                ARRAYSIZE(featureLevels),
                D3D11_SDK_VERSION,
                baseDevice.ReleaseAndGetAddressOf(),
                nullptr,
                nullptr);
            if (SUCCEEDED(hr))
            {
                break;
            }
        }
        if (FAILED(hr))
        {
            return hr;
        }
        return baseDevice.As(&device);
    }

    std::shared_ptr<Font> Font::Allocate(const FontParameters &fp)
    {
        return std::make_shared<FontDirectWrite>(fp);
    }

    std::unique_ptr<Surface> Surface::Allocate(Scintilla::Technology)
    {
        return std::make_unique<SurfaceD2DWinUI>();
    }
}
