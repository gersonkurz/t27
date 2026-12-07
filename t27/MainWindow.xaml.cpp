#include "pch.h"
#include "MainWindow.xaml.h"
#if __has_include("MainWindow.g.cpp")
#include "MainWindow.g.cpp"
#endif

#include <format>
#include <string_view>

#include "ILexer.h"
#include "Lexilla.h"
#include "SciLexer.h"
#include "ScintillaWinUI.h"

namespace winrt::T27::implementation
{
    namespace
    {
        // Convert 0xRRGGBB to Scintilla's 0x00BBGGRR Colour
        constexpr Scintilla::Colour RgbToSci(uint32_t rgb) noexcept
        {
            const uint32_t r = (rgb >> 16) & 0xFF;
            const uint32_t g = (rgb >> 8) & 0xFF;
            const uint32_t b = rgb & 0xFF;
            return static_cast<Scintilla::Colour>((b << 16) | (g << 8) | r);
        }

        // Convert 0xRRGGBB + alpha to Scintilla's 0xAABBGGRR ColourAlpha
        constexpr Scintilla::ColourAlpha RgbaToSci(uint32_t rgb, uint32_t alpha) noexcept
        {
            return static_cast<Scintilla::ColourAlpha>((alpha << 24) | static_cast<uint32_t>(RgbToSci(rgb)));
        }

        // Base16 Tomorrow Night palette
        namespace Base16
        {
            constexpr uint32_t base00 = 0x1D1F21; // Default Background
            constexpr uint32_t base01 = 0x282A2E; // Lighter Background (gutter / caret line)
            constexpr uint32_t base02 = 0x373B41; // Selection Background
            constexpr uint32_t base03 = 0x969896; // Comments, Line Numbers
            constexpr uint32_t base05 = 0xC5C8C6; // Default Foreground
            constexpr uint32_t base08 = 0xCC6666; // Variables / Preprocessor
            constexpr uint32_t base09 = 0xDE935F; // Numbers / Constants
            constexpr uint32_t base0A = 0xF0C674; // Types / Classes
            constexpr uint32_t base0B = 0xB5BD68; // Strings
            constexpr uint32_t base0C = 0x8ABEB7; // Regex / Escape / Operators
            constexpr uint32_t base0D = 0x81A2BE; // Functions / Accent
            constexpr uint32_t base0E = 0xB294BB; // Keywords
        }

        constexpr const char *kSampleCpp =
R"cpp(// T27 — Native WinUI 3 + Direct2D/DirectWrite + Scintilla + Lexilla
#include <cstdint>
#include <iostream>
#include <string_view>
#include <vector>

namespace t27
{
    struct BenchmarkResult
    {
        std::string_view label;
        uint64_t bytesProcessed = 0;
        double elapsedMs = 0.0;
    };

    // Demonstrate syntax highlighting, selection, scrolling, and live editing.
    double ThroughputMBps(const BenchmarkResult &r) noexcept
    {
        if (r.elapsedMs <= 0.0)
        {
            return 0.0;
        }
        const double megabytes = static_cast<double>(r.bytesProcessed) / (1024.0 * 1024.0);
        return megabytes / (r.elapsedMs / 1000.0);
    }
}

int main()
{
    const std::vector<t27::BenchmarkResult> runs = {
        { "Viewport paint (60 lines)",  4096,               0.42 },
        { "Async ILoader (500 MB)",     500ull * 1024 * 1024, 310.0 },
        { "Large-file scroll (2 GB)",   2048ull * 1024 * 1024, 0.38 },
    };

    for (const auto &run : runs)
    {
        std::cout << run.label << ": " << t27::ThroughputMBps(run) << " MB/s\n";
    }
    return 0;
}
)cpp";
    }

    MainWindow::MainWindow()
    {
        InitializeComponent();

        m_editor = ScintillaWinUI::ScintillaControl::Create();
        EditorHost().Child(m_editor->RootElement());

        ConfigureEditor();

        const int lexerCount = GetLexerCount();
        const auto version = winrt::to_hstring(ScintillaWinUI::VersionTag());
        StatusText().Text(std::format(L"{} | Lexilla ({} lexers) | C++ | UTF-8", std::wstring_view{ version }, lexerCount));
        UpdateCaretStatus();

        Closed([this](auto const &, auto const &)
        {
            if (m_editor)
            {
                m_editor->Shutdown();
                m_editor.reset();
            }
        });
    }

    void MainWindow::ConfigureEditor()
    {
        auto &sci = m_editor->Call();

        // DirectWrite + UTF-8
        sci.SetTechnology(Scintilla::Technology::DirectWrite);
        sci.SetCodePage(65001);
        sci.SetScrollWidthTracking(true);
        sci.SetScrollWidth(200);

        // Default style (Base16 Tomorrow Night)
        constexpr int kStyleDefault = static_cast<int>(Scintilla::StylesCommon::Default);
        constexpr int kStyleLineNumber = static_cast<int>(Scintilla::StylesCommon::LineNumber);
        sci.StyleSetFont(kStyleDefault, "Cascadia Mono");
        sci.StyleSetSize(kStyleDefault, 11);
        sci.StyleSetFore(kStyleDefault, RgbToSci(Base16::base05));
        sci.StyleSetBack(kStyleDefault, RgbToSci(Base16::base00));
        sci.StyleClearAll();

        // Line number margin
        sci.StyleSetFore(kStyleLineNumber, RgbToSci(Base16::base03));
        sci.StyleSetBack(kStyleLineNumber, RgbToSci(Base16::base01));
        sci.SetMarginTypeN(0, Scintilla::MarginType::Number);
        sci.SetMarginWidthN(0, 48);
        sci.SetMarginWidthN(1, 12);

        // Caret & current line highlight
        sci.SetElementColour(Scintilla::Element::Caret, RgbaToSci(Base16::base05, 0xFF));
        sci.SetCaretWidth(2);
        sci.SetCaretLineVisible(true);
        sci.SetCaretLineLayer(Scintilla::Layer::UnderText);
        sci.SetElementColour(Scintilla::Element::CaretLineBack, RgbaToSci(Base16::base01, 0xCC));

        // Explicit selection contrast (SC_LAYER_UNDER_TEXT + accent base0D alpha)
        sci.SetSelectionLayer(Scintilla::Layer::UnderText);
        sci.SetElementColour(Scintilla::Element::SelectionBack, RgbaToSci(Base16::base0D, 0x55));
        sci.SetElementColour(Scintilla::Element::SelectionInactiveBack, RgbaToSci(Base16::base02, 0x88));

        // Attach Lexilla C++ lexer
        if (Scintilla::ILexer5 *lexer = CreateLexer("cpp"))
        {
            sci.SetILexer(lexer);
            sci.SetKeyWords(0,
                "alignas alignof auto bool break case catch char char8_t char16_t char32_t class const consteval "
                "constexpr constinit continue decltype default delete do double else enum explicit export extern "
                "false float for friend goto if inline int long mutable namespace new noexcept nullptr operator "
                "private protected public register return short signed sizeof static static_assert static_cast "
                "struct switch template this throw true try typedef typeid typename union unsigned using virtual "
                "void volatile while");
            sci.SetKeyWords(1,
                "uint8_t uint16_t uint32_t uint64_t int8_t int16_t int32_t int64_t size_t ptrdiff_t "
                "string string_view vector unique_ptr shared_ptr optional std");

            sci.StyleSetFore(SCE_C_COMMENT, RgbToSci(Base16::base03));
            sci.StyleSetFore(SCE_C_COMMENTLINE, RgbToSci(Base16::base03));
            sci.StyleSetFore(SCE_C_COMMENTDOC, RgbToSci(Base16::base03));
            sci.StyleSetItalic(SCE_C_COMMENT, true);
            sci.StyleSetItalic(SCE_C_COMMENTLINE, true);
            sci.StyleSetFore(SCE_C_NUMBER, RgbToSci(Base16::base09));
            sci.StyleSetFore(SCE_C_WORD, RgbToSci(Base16::base0E));
            sci.StyleSetFore(SCE_C_WORD2, RgbToSci(Base16::base0A));
            sci.StyleSetFore(SCE_C_STRING, RgbToSci(Base16::base0B));
            sci.StyleSetFore(SCE_C_CHARACTER, RgbToSci(Base16::base0B));
            sci.StyleSetFore(SCE_C_STRINGRAW, RgbToSci(Base16::base0B));
            sci.StyleSetFore(SCE_C_PREPROCESSOR, RgbToSci(Base16::base08));
            sci.StyleSetFore(SCE_C_OPERATOR, RgbToSci(Base16::base0C));
            sci.StyleSetFore(SCE_C_IDENTIFIER, RgbToSci(Base16::base05));
        }

        // Load sample text
        sci.SetText(kSampleCpp);
        sci.EmptyUndoBuffer();
        sci.SetSavePoint();
        sci.Colourise(0, -1);

        // Listen for UpdateUI notifications to update the status bar
        m_editor->SetNotifyCallback([this](const Scintilla::NotificationData &scn)
        {
            if (scn.nmhdr.code == Scintilla::Notification::UpdateUI ||
                scn.nmhdr.code == Scintilla::Notification::Modified)
            {
                UpdateCaretStatus();
            }
        });
    }

    void MainWindow::UpdateCaretStatus()
    {
        if (!m_editor)
        {
            return;
        }
        auto &sci = m_editor->Call();
        const Scintilla::Position pos = sci.CurrentPos();
        const Scintilla::Line line = sci.LineFromPosition(pos) + 1;
        const Scintilla::Position col = sci.Column(pos) + 1;
        const Scintilla::Position selStart = sci.SelectionStart();
        const Scintilla::Position selEnd = sci.SelectionEnd();
        const Scintilla::Position selLen = (selEnd > selStart) ? (selEnd - selStart) : 0;

        if (selLen > 0)
        {
            CaretText().Text(std::format(L"Ln {}, Col {} ({} selected)", line, col, selLen));
        }
        else
        {
            CaretText().Text(std::format(L"Ln {}, Col {}", line, col));
        }
    }
}
