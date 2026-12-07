#include "pch.h"
#include "Theme.h"
#include "SciLexer.h"

namespace T27
{
    const std::vector<Base16Palette> &BuiltinThemes()
    {
        static const std::vector<Base16Palette> themes = {
            {
                "tomorrow-night", "Tomorrow Night", true,
                {
                    0x1D1F21, 0x282A2E, 0x373B41, 0x969896,
                    0xB4B7B4, 0xC5C8C6, 0xE0E0E0, 0xFFFFFF,
                    0xCC6666, 0xDE935F, 0xF0C674, 0xB5BD68,
                    0x8ABEB7, 0x81A2BE, 0xB294BB, 0xA3685A
                }
            },
            {
                "one-dark", "One Dark", true,
                {
                    0x282C34, 0x353B45, 0x3E4451, 0x545862,
                    0x565C64, 0xABB2BF, 0xB6BDCA, 0xC8CCD4,
                    0xE06C75, 0xD19A66, 0xE5C07B, 0x98C379,
                    0x56B6C2, 0x61AFEF, 0xC678DD, 0xBE5046
                }
            },
            {
                "gruvbox-dark", "Gruvbox Dark", true,
                {
                    0x282828, 0x3C3836, 0x504945, 0x665C54,
                    0xBDAE93, 0xD5C4A1, 0xEBDBB2, 0xFBF1C7,
                    0xFB4934, 0xFE8019, 0xFABD2F, 0xB8BB26,
                    0x8EC07C, 0x83A598, 0xD3869B, 0xD65D0E
                }
            },
            {
                "dracula", "Dracula", true,
                {
                    0x282936, 0x3A3C4E, 0x4D4F68, 0x626483,
                    0x62D6E8, 0xE9E9F4, 0xF1F2F8, 0xF7F7FB,
                    0xEA51B2, 0xB45BCF, 0x00F769, 0xEBFF87,
                    0xA1EFE4, 0x62D6E8, 0xB45BCF, 0x00F769
                }
            },
            {
                "nord", "Nord", true,
                {
                    0x2E3440, 0x3B4252, 0x434C5E, 0x4C566A,
                    0xD8DEE9, 0xE5E9F0, 0xECEFF4, 0x8FBCBB,
                    0xBF616A, 0xD08770, 0xEBCB8B, 0xA3BE8C,
                    0x88C0D0, 0x81A1C1, 0xB48EAD, 0x5E81AC
                }
            },
            {
                "catppuccin-mocha", "Catppuccin Mocha", true,
                {
                    0x1E1E2E, 0x181825, 0x313244, 0x45475A,
                    0x585B70, 0xCDD6F4, 0xF5E0DC, 0xB4BEFE,
                    0xF38BA8, 0xFAB387, 0xF9E2AF, 0xA6E3A1,
                    0x94E2D5, 0x89B4FA, 0xCBA6F7, 0xF2CDCD
                }
            },
            {
                "monokai", "Monokai", true,
                {
                    0x272822, 0x383830, 0x49483E, 0x75715E,
                    0xA59F85, 0xF8F8F2, 0xF5F4F1, 0xF9F8F5,
                    0xF92672, 0xFD971F, 0xF4BF75, 0xA6E22E,
                    0xA1EFE4, 0x66D9EF, 0xAE81FF, 0xCC6633
                }
            },
            {
                "solarized-dark", "Solarized Dark", true,
                {
                    0x002B36, 0x073642, 0x586E75, 0x657B83,
                    0x839496, 0x93A1A1, 0xEEE8D5, 0xFDF6E3,
                    0xDC322F, 0xCB4B16, 0xB58900, 0x859900,
                    0x2AA198, 0x268BD2, 0x6C71C4, 0xD33682
                }
            },
            {
                "solarized-light", "Solarized Light", false,
                {
                    0xFDF6E3, 0xEEE8D5, 0x93A1A1, 0x839496,
                    0x657B83, 0x586E75, 0x073642, 0x002B36,
                    0xDC322F, 0xCB4B16, 0xB58900, 0x859900,
                    0x2AA198, 0x268BD2, 0x6C71C4, 0xD33682
                }
            },
            {
                "github-light", "GitHub Light", false,
                {
                    0xFFFFFF, 0xF5F5F5, 0xC8C8FA, 0x969896,
                    0xE8E8E8, 0x333333, 0xFFFFFF, 0xFFFFFF,
                    0xED6A43, 0x0086B3, 0x795DA3, 0x183691,
                    0x183691, 0x795DA3, 0xA71D5D, 0x333333
                }
            }
        };
        return themes;
    }

    const Base16Palette &FindThemeById(std::string_view id)
    {
        const auto &themes = BuiltinThemes();
        for (const auto &t : themes)
        {
            if (t.id == id)
            {
                return t;
            }
        }
        return themes.front();
    }

    void ApplyThemeToScintilla(
        Scintilla::ScintillaCall &sci,
        const Base16Palette &theme,
        std::string_view fontFamily,
        int fontSizePt,
        std::string_view lexerName)
    {
        constexpr int kStyleDefault = static_cast<int>(Scintilla::StylesCommon::Default);
        constexpr int kStyleLineNumber = static_cast<int>(Scintilla::StylesCommon::LineNumber);
        constexpr int kStyleBraceLight = static_cast<int>(Scintilla::StylesCommon::BraceLight);
        constexpr int kStyleBraceBad = static_cast<int>(Scintilla::StylesCommon::BraceBad);
        constexpr int kStyleIndentGuide = static_cast<int>(Scintilla::StylesCommon::IndentGuide);

        const std::string font(fontFamily.empty() ? "Cascadia Mono" : fontFamily);
        sci.StyleSetFont(kStyleDefault, font.c_str());
        sci.StyleSetSize(kStyleDefault, fontSizePt > 4 ? fontSizePt : 11);
        sci.StyleSetFore(kStyleDefault, RgbToSci(theme.base[0x05]));
        sci.StyleSetBack(kStyleDefault, RgbToSci(theme.base[0x00]));
        sci.StyleClearAll();

        // Line numbers & margins
        sci.StyleSetFore(kStyleLineNumber, RgbToSci(theme.base[0x03]));
        sci.StyleSetBack(kStyleLineNumber, RgbToSci(theme.base[0x01]));
        sci.StyleSetFore(kStyleIndentGuide, RgbToSci(theme.base[0x02]));
        sci.StyleSetBack(kStyleIndentGuide, RgbToSci(theme.base[0x00]));
        sci.StyleSetFore(kStyleBraceLight, RgbToSci(theme.base[0x0A]));
        sci.StyleSetBack(kStyleBraceLight, RgbToSci(theme.base[0x02]));
        sci.StyleSetBold(kStyleBraceLight, true);
        sci.StyleSetFore(kStyleBraceBad, RgbToSci(theme.base[0x08]));
        sci.StyleSetBack(kStyleBraceBad, RgbToSci(theme.base[0x02]));

        // Caret & current line
        sci.SetElementColour(Scintilla::Element::Caret, RgbaToSci(theme.base[0x05], 0xFF));
        sci.SetCaretWidth(2);
        sci.SetCaretLineVisible(true);
        sci.SetCaretLineLayer(Scintilla::Layer::UnderText);
        sci.SetElementColour(Scintilla::Element::CaretLineBack, RgbaToSci(theme.base[0x01], 0xCC));

        // Explicit selection contrast (SC_LAYER_UNDER_TEXT + accent base0D alpha)
        sci.SetSelectionLayer(Scintilla::Layer::UnderText);
        sci.SetElementColour(Scintilla::Element::SelectionBack, RgbaToSci(theme.base[0x0D], 0x55));
        sci.SetElementColour(Scintilla::Element::SelectionInactiveBack, RgbaToSci(theme.base[0x02], 0x88));

        // Syntax styles per lexer
        if (lexerName == "cpp" || lexerName == "rust")
        {
            if (lexerName == "cpp")
            {
                sci.StyleSetFore(SCE_C_COMMENT, RgbToSci(theme.base[0x03]));
                sci.StyleSetFore(SCE_C_COMMENTLINE, RgbToSci(theme.base[0x03]));
                sci.StyleSetFore(SCE_C_COMMENTDOC, RgbToSci(theme.base[0x03]));
                sci.StyleSetItalic(SCE_C_COMMENT, true);
                sci.StyleSetItalic(SCE_C_COMMENTLINE, true);
                sci.StyleSetFore(SCE_C_NUMBER, RgbToSci(theme.base[0x09]));
                sci.StyleSetFore(SCE_C_WORD, RgbToSci(theme.base[0x0E]));
                sci.StyleSetFore(SCE_C_WORD2, RgbToSci(theme.base[0x0A]));
                sci.StyleSetFore(SCE_C_STRING, RgbToSci(theme.base[0x0B]));
                sci.StyleSetFore(SCE_C_CHARACTER, RgbToSci(theme.base[0x0B]));
                sci.StyleSetFore(SCE_C_STRINGRAW, RgbToSci(theme.base[0x0B]));
                sci.StyleSetFore(SCE_C_PREPROCESSOR, RgbToSci(theme.base[0x08]));
                sci.StyleSetFore(SCE_C_OPERATOR, RgbToSci(theme.base[0x0C]));
                sci.StyleSetFore(SCE_C_IDENTIFIER, RgbToSci(theme.base[0x05]));
            }
            else
            {
                sci.StyleSetFore(SCE_RUST_COMMENTBLOCK, RgbToSci(theme.base[0x03]));
                sci.StyleSetFore(SCE_RUST_COMMENTLINE, RgbToSci(theme.base[0x03]));
                sci.StyleSetItalic(SCE_RUST_COMMENTLINE, true);
                sci.StyleSetFore(SCE_RUST_NUMBER, RgbToSci(theme.base[0x09]));
                sci.StyleSetFore(SCE_RUST_WORD, RgbToSci(theme.base[0x0E]));
                sci.StyleSetFore(SCE_RUST_WORD2, RgbToSci(theme.base[0x0A]));
                sci.StyleSetFore(SCE_RUST_STRING, RgbToSci(theme.base[0x0B]));
                sci.StyleSetFore(SCE_RUST_STRINGR, RgbToSci(theme.base[0x0B]));
                sci.StyleSetFore(SCE_RUST_CHARACTER, RgbToSci(theme.base[0x0B]));
                sci.StyleSetFore(SCE_RUST_OPERATOR, RgbToSci(theme.base[0x0C]));
                sci.StyleSetFore(SCE_RUST_MACRO, RgbToSci(theme.base[0x08]));
                sci.StyleSetFore(SCE_RUST_LIFETIME, RgbToSci(theme.base[0x0D]));
            }
        }
        else if (lexerName == "python")
        {
            sci.StyleSetFore(SCE_P_COMMENTLINE, RgbToSci(theme.base[0x03]));
            sci.StyleSetFore(SCE_P_COMMENTBLOCK, RgbToSci(theme.base[0x03]));
            sci.StyleSetItalic(SCE_P_COMMENTLINE, true);
            sci.StyleSetFore(SCE_P_NUMBER, RgbToSci(theme.base[0x09]));
            sci.StyleSetFore(SCE_P_STRING, RgbToSci(theme.base[0x0B]));
            sci.StyleSetFore(SCE_P_CHARACTER, RgbToSci(theme.base[0x0B]));
            sci.StyleSetFore(SCE_P_TRIPLE, RgbToSci(theme.base[0x0B]));
            sci.StyleSetFore(SCE_P_TRIPLEDOUBLE, RgbToSci(theme.base[0x0B]));
            sci.StyleSetFore(SCE_P_WORD, RgbToSci(theme.base[0x0E]));
            sci.StyleSetFore(SCE_P_WORD2, RgbToSci(theme.base[0x0A]));
            sci.StyleSetFore(SCE_P_CLASSNAME, RgbToSci(theme.base[0x0A]));
            sci.StyleSetFore(SCE_P_DEFNAME, RgbToSci(theme.base[0x0D]));
            sci.StyleSetFore(SCE_P_OPERATOR, RgbToSci(theme.base[0x0C]));
            sci.StyleSetFore(SCE_P_DECORATOR, RgbToSci(theme.base[0x08]));
        }
        else if (lexerName == "json")
        {
            sci.StyleSetFore(SCE_JSON_NUMBER, RgbToSci(theme.base[0x09]));
            sci.StyleSetFore(SCE_JSON_STRING, RgbToSci(theme.base[0x0B]));
            sci.StyleSetFore(SCE_JSON_PROPERTYNAME, RgbToSci(theme.base[0x0D]));
            sci.StyleSetFore(SCE_JSON_KEYWORD, RgbToSci(theme.base[0x0E]));
            sci.StyleSetFore(SCE_JSON_OPERATOR, RgbToSci(theme.base[0x0C]));
            sci.StyleSetFore(SCE_JSON_LINECOMMENT, RgbToSci(theme.base[0x03]));
            sci.StyleSetFore(SCE_JSON_BLOCKCOMMENT, RgbToSci(theme.base[0x03]));
        }
        else if (lexerName == "yaml")
        {
            sci.StyleSetFore(SCE_YAML_COMMENT, RgbToSci(theme.base[0x03]));
            sci.StyleSetItalic(SCE_YAML_COMMENT, true);
            sci.StyleSetFore(SCE_YAML_IDENTIFIER, RgbToSci(theme.base[0x0D]));
            sci.StyleSetFore(SCE_YAML_KEYWORD, RgbToSci(theme.base[0x0E]));
            sci.StyleSetFore(SCE_YAML_NUMBER, RgbToSci(theme.base[0x09]));
            sci.StyleSetFore(SCE_YAML_TEXT, RgbToSci(theme.base[0x0B]));
            sci.StyleSetFore(SCE_YAML_OPERATOR, RgbToSci(theme.base[0x0C]));
        }
        else if (lexerName == "markdown")
        {
            sci.StyleSetFore(SCE_MARKDOWN_HEADER1, RgbToSci(theme.base[0x0D]));
            sci.StyleSetBold(SCE_MARKDOWN_HEADER1, true);
            sci.StyleSetFore(SCE_MARKDOWN_HEADER2, RgbToSci(theme.base[0x0D]));
            sci.StyleSetBold(SCE_MARKDOWN_HEADER2, true);
            sci.StyleSetFore(SCE_MARKDOWN_HEADER3, RgbToSci(theme.base[0x0A]));
            sci.StyleSetFore(SCE_MARKDOWN_STRONG1, RgbToSci(theme.base[0x09]));
            sci.StyleSetBold(SCE_MARKDOWN_STRONG1, true);
            sci.StyleSetFore(SCE_MARKDOWN_EM1, RgbToSci(theme.base[0x0E]));
            sci.StyleSetItalic(SCE_MARKDOWN_EM1, true);
            sci.StyleSetFore(SCE_MARKDOWN_CODE, RgbToSci(theme.base[0x0B]));
            sci.StyleSetFore(SCE_MARKDOWN_CODE2, RgbToSci(theme.base[0x0B]));
            sci.StyleSetFore(SCE_MARKDOWN_CODEBK, RgbToSci(theme.base[0x0B]));
            sci.StyleSetFore(SCE_MARKDOWN_LINK, RgbToSci(theme.base[0x0C]));
        }
        else if (lexerName == "xml" || lexerName == "hypertext")
        {
            sci.StyleSetFore(SCE_H_TAG, RgbToSci(theme.base[0x08]));
            sci.StyleSetFore(SCE_H_TAGUNKNOWN, RgbToSci(theme.base[0x08]));
            sci.StyleSetFore(SCE_H_ATTRIBUTE, RgbToSci(theme.base[0x0A]));
            sci.StyleSetFore(SCE_H_ATTRIBUTEUNKNOWN, RgbToSci(theme.base[0x0A]));
            sci.StyleSetFore(SCE_H_DOUBLESTRING, RgbToSci(theme.base[0x0B]));
            sci.StyleSetFore(SCE_H_SINGLESTRING, RgbToSci(theme.base[0x0B]));
            sci.StyleSetFore(SCE_H_COMMENT, RgbToSci(theme.base[0x03]));
            sci.StyleSetItalic(SCE_H_COMMENT, true);
            sci.StyleSetFore(SCE_H_NUMBER, RgbToSci(theme.base[0x09]));
        }
        else if (lexerName == "toml")
        {
            sci.StyleSetFore(SCE_TOML_COMMENT, RgbToSci(theme.base[0x03]));
            sci.StyleSetItalic(SCE_TOML_COMMENT, true);
            sci.StyleSetFore(SCE_TOML_IDENTIFIER, RgbToSci(theme.base[0x0D]));
            sci.StyleSetFore(SCE_TOML_KEYWORD, RgbToSci(theme.base[0x0E]));
            sci.StyleSetFore(SCE_TOML_NUMBER, RgbToSci(theme.base[0x09]));
            sci.StyleSetFore(SCE_TOML_TABLE, RgbToSci(theme.base[0x0A]));
            sci.StyleSetFore(SCE_TOML_STRING_SQ, RgbToSci(theme.base[0x0B]));
            sci.StyleSetFore(SCE_TOML_STRING_DQ, RgbToSci(theme.base[0x0B]));
            sci.StyleSetFore(SCE_TOML_OPERATOR, RgbToSci(theme.base[0x0C]));
        }
        else if (lexerName == "powershell")
        {
            sci.StyleSetFore(SCE_POWERSHELL_COMMENT, RgbToSci(theme.base[0x03]));
            sci.StyleSetFore(SCE_POWERSHELL_COMMENTSTREAM, RgbToSci(theme.base[0x03]));
            sci.StyleSetFore(SCE_POWERSHELL_NUMBER, RgbToSci(theme.base[0x09]));
            sci.StyleSetFore(SCE_POWERSHELL_STRING, RgbToSci(theme.base[0x0B]));
            sci.StyleSetFore(SCE_POWERSHELL_CHARACTER, RgbToSci(theme.base[0x0B]));
            sci.StyleSetFore(SCE_POWERSHELL_VARIABLE, RgbToSci(theme.base[0x08]));
            sci.StyleSetFore(SCE_POWERSHELL_KEYWORD, RgbToSci(theme.base[0x0E]));
            sci.StyleSetFore(SCE_POWERSHELL_CMDLET, RgbToSci(theme.base[0x0D]));
            sci.StyleSetFore(SCE_POWERSHELL_OPERATOR, RgbToSci(theme.base[0x0C]));
        }
    }
}
