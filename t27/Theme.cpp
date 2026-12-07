#include "pch.h"
#include "Theme.h"
#include "SciLexer.h"

#include <algorithm>
#include <cctype>
#include <dwrite_1.h>
#include <filesystem>
#include <fstream>
#include <wrl/client.h>

namespace T27
{
    namespace
    {
        std::string Trim(std::string_view sv)
        {
            size_t s = 0;
            while (s < sv.size() && std::isspace(static_cast<unsigned char>(sv[s]))) ++s;
            size_t e = sv.size();
            while (e > s && std::isspace(static_cast<unsigned char>(sv[e - 1]))) --e;
            return std::string(sv.substr(s, e - s));
        }

        std::string Unquote(std::string s)
        {
            if (s.size() >= 2 && ((s.front() == '"' && s.back() == '"') || (s.front() == '\'' && s.back() == '\'')))
            {
                return s.substr(1, s.size() - 2);
            }
            return s;
        }

        std::optional<uint32_t> ParseHexRgb(std::string_view sv)
        {
            if (!sv.empty() && sv.front() == '#') sv.remove_prefix(1);
            if (sv.size() != 6) return std::nullopt;
            uint32_t val = 0;
            for (char c : sv)
            {
                val <<= 4;
                if (c >= '0' && c <= '9') val |= static_cast<uint32_t>(c - '0');
                else if (c >= 'a' && c <= 'f') val |= static_cast<uint32_t>(10 + c - 'a');
                else if (c >= 'A' && c <= 'F') val |= static_cast<uint32_t>(10 + c - 'A');
                else return std::nullopt;
            }
            return val;
        }

        bool IsColorDark(uint32_t rgb) noexcept
        {
            const double r = static_cast<double>((rgb >> 16) & 0xFF);
            const double g = static_cast<double>((rgb >> 8) & 0xFF);
            const double b = static_cast<double>(rgb & 0xFF);
            const double lum = 0.2126 * r + 0.7152 * g + 0.0722 * b;
            return lum < 128.0;
        }
    }

    // Complete Base16 catalog (8 Light + 15 Dark, matching blitter-gemini's 22 built-in schemes + GitHub Light)
    const std::vector<Base16Palette> &BuiltinThemes()
    {
        static const std::vector<Base16Palette> themes = {
            // ---- Light Themes ----
            {
                "catppuccin-latte", "Catppuccin Latte", false,
                {
                    0xEFF1F5, 0xE6E9EF, 0xCCD0DA, 0xBCC0CC,
                    0xACB0BE, 0x4C4F69, 0xDC8A78, 0x7287FD,
                    0xD20F39, 0xFE640B, 0xDF8E1D, 0x40A02B,
                    0x179299, 0x1E66F5, 0x8839EF, 0xDD7878
                }
            },
            {
                "default-light", "Default Light", false,
                {
                    0xF8F8F8, 0xE8E8E8, 0xD8D8D8, 0xB8B8B8,
                    0x585858, 0x383838, 0x282828, 0x181818,
                    0xAB4642, 0xDC9656, 0xF7CA88, 0xA1B56C,
                    0x86C1B9, 0x7CAFC2, 0xBA8BAF, 0xA16946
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
            },
            {
                "gruvbox-light-hard", "Gruvbox Light Hard", false,
                {
                    0xF9F5D7, 0xEBDBB2, 0xD5C4A1, 0xBDAE93,
                    0x665C54, 0x504945, 0x3C3836, 0x282828,
                    0x9D0006, 0xAF3A03, 0xB57614, 0x79740E,
                    0x427B58, 0x076678, 0x8F3F71, 0xD65D0E
                }
            },
            {
                "one-light", "One Light", false,
                {
                    0xFAFAFA, 0xF0F0F1, 0xE5E5E6, 0xA0A1A7,
                    0x696C77, 0x383A42, 0x202227, 0x090A0B,
                    0xCA1243, 0xD75F00, 0xC18401, 0x50A14F,
                    0x0184BC, 0x4078F2, 0xA626A4, 0x986801
                }
            },
            {
                "rose-pine-dawn", "Rose Pine Dawn", false,
                {
                    0xFAF4ED, 0xFFFAF3, 0xF2E9DE, 0x9893A5,
                    0x797593, 0x575279, 0x575279, 0xCECACD,
                    0xB4637A, 0xEA9D34, 0xD7827E, 0x286983,
                    0x56949F, 0x907AA9, 0xEA9D34, 0xCECACD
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
                "tomorrow", "Tomorrow", false,
                {
                    0xFFFFFF, 0xE0E0E0, 0xC5C8C6, 0xB4B7B4,
                    0x969896, 0x373B41, 0x282A2E, 0x1D1F21,
                    0xC82829, 0xF5871F, 0xEAB700, 0x718C00,
                    0x3E999F, 0x4271AE, 0x8959A8, 0xA3685A
                }
            },

            // ---- Dark Themes ----
            {
                "catppuccin-macchiato", "Catppuccin Macchiato", true,
                {
                    0x24273A, 0x1E2030, 0x363A4F, 0x494D64,
                    0x5B6078, 0xCAD3F5, 0xF4DBD6, 0xB7BDF8,
                    0xED8796, 0xF5A97F, 0xEED49F, 0xA6DA95,
                    0x8BD5CA, 0x8AADF4, 0xC6A0F6, 0xF0C6C6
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
                "default-dark", "Default Dark", true,
                {
                    0x181818, 0x282828, 0x383838, 0x585858,
                    0xB8B8B8, 0xD8D8D8, 0xE8E8E8, 0xF8F8F8,
                    0xAB4642, 0xDC9656, 0xF7CA88, 0xA1B56C,
                    0x86C1B9, 0x7CAFC2, 0xBA8BAF, 0xA16946
                }
            },
            {
                "dracula", "Dracula", true,
                {
                    0x282A36, 0x21222C, 0x44475A, 0x6272A4,
                    0x9EA8C7, 0xF8F8F2, 0xF8F8F2, 0xFFFFFF,
                    0xFF5555, 0xFFB86C, 0xF1FA8C, 0x50FA7B,
                    0x8BE9FD, 0xBD93F9, 0xFF79C6, 0x993333
                }
            },
            {
                "everforest-dark-hard", "Everforest Dark Hard", true,
                {
                    0x272E33, 0x2E383C, 0x414B50, 0x859289,
                    0x9DA9A0, 0xD3C6AA, 0xEDEADA, 0xFFFBEF,
                    0xE67E80, 0xE69875, 0xDBBC7F, 0xA7C080,
                    0x83C092, 0x7FBBB3, 0xD699B6, 0x9DA9A0
                }
            },
            {
                "gruvbox-dark-hard", "Gruvbox Dark Hard", true,
                {
                    0x1D2021, 0x3C3836, 0x504945, 0x665C54,
                    0xBDAE93, 0xD5C4A1, 0xEBDBB2, 0xFBF1C7,
                    0xFB4934, 0xFE8019, 0xFABD2F, 0xB8BB26,
                    0x8EC07C, 0x83A598, 0xD3869B, 0xD65D0E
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
                "nord", "Nord", true,
                {
                    0x2E3440, 0x3B4252, 0x434C5E, 0x4C566A,
                    0xD8DEE9, 0xE5E9F0, 0xECEFF4, 0x8FBCBB,
                    0xBF616A, 0xD08770, 0xEBCB8B, 0xA3BE8C,
                    0x88C0D0, 0x81A1C1, 0xB48EAD, 0x5E81AC
                }
            },
            {
                "onedark", "OneDark", true,
                {
                    0x282C34, 0x353B45, 0x3E4451, 0x545862,
                    0x565C64, 0xABB2BF, 0xB6BDCA, 0xC8CCD4,
                    0xE06C75, 0xD19A66, 0xE5C07B, 0x98C379,
                    0x56B6C2, 0x61AFEF, 0xC678DD, 0xBE5046
                }
            },
            {
                "rose-pine", "Rose Pine", true,
                {
                    0x191724, 0x1F1D2E, 0x26233A, 0x6E6A86,
                    0x908CAA, 0xE0DEF4, 0xE0DEF4, 0x524F67,
                    0xEB6F92, 0xF6C177, 0xEBBCBA, 0x31748F,
                    0x9CCFD8, 0xC4A7E7, 0xF6C177, 0x524F67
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
                "tokyo-night-dark", "Tokyo Night Dark", true,
                {
                    0x1A1B26, 0x16161E, 0x2F3549, 0x444B6A,
                    0x787C99, 0xA9B1D6, 0xCBCCD1, 0xD5D6DB,
                    0xC0CAF5, 0xA9B1D6, 0x0DB9D7, 0x9ECE6A,
                    0xB4F9F8, 0x2AC3DE, 0xBB9AF7, 0xF7768E
                }
            },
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
                "tomorrow-night-blue", "Tomorrow Night Blue", true,
                {
                    0x002451, 0x00346E, 0x003F8E, 0x7285B7,
                    0xA3B2D6, 0xFFFFFF, 0xFFFFFF, 0xFFFFFF,
                    0xFF9DA4, 0xFFC58F, 0xFFEEAD, 0xD1F1A9,
                    0x99FFFF, 0xBBDAFF, 0xEBBBFF, 0xD18F52
                }
            },
            {
                "tomorrow-night-eighties", "Tomorrow Night Eighties", true,
                {
                    0x2D2D2D, 0x393939, 0x515151, 0x999999,
                    0xB4B7B4, 0xCCCCCC, 0xE0E0E0, 0xFFFFFF,
                    0xF2777A, 0xF99157, 0xFFCC66, 0x99CC99,
                    0x66CCCC, 0x6699CC, 0xCC99CC, 0xA3685A
                }
            }
        };
        return themes;
    }

    const Base16Palette &FindThemeById(std::string_view id)
    {
        const auto &themes = BuiltinThemes();
        // Back-compat aliases
        if (id == "one-dark") id = "onedark";
        if (id == "gruvbox-dark") id = "gruvbox-dark-hard";
        for (const auto &t : themes)
        {
            if (t.id == id)
            {
                return t;
            }
        }
        // Default to Tomorrow Night
        for (const auto &t : themes)
        {
            if (t.id == "tomorrow-night")
            {
                return t;
            }
        }
        return themes.front();
    }

    std::optional<Base16Palette> LoadBase16YamlFile(const std::wstring &filePath)
    {
        const std::filesystem::path p(filePath);
        std::ifstream in(p);
        if (!in)
        {
            return std::nullopt;
        }

        Base16Palette pal{};
        pal.id = p.stem().string();
        pal.name = pal.id;
        int slotsFound = 0;

        std::string line;
        while (std::getline(in, line))
        {
            const auto colon = line.find(':');
            if (colon == std::string::npos) continue;
            const std::string key = Trim(std::string_view(line).substr(0, colon));
            std::string val = Trim(std::string_view(line).substr(colon + 1));
            // Strip trailing YAML comments after quoted value
            if (!val.empty() && (val.front() == '"' || val.front() == '\''))
            {
                const char q = val.front();
                const auto endQ = val.find(q, 1);
                if (endQ != std::string::npos)
                {
                    val = val.substr(1, endQ - 1);
                }
            }
            else
            {
                const auto hashPos = val.find('#');
                if (hashPos != std::string::npos && hashPos > 0)
                {
                    val = Trim(std::string_view(val).substr(0, hashPos));
                }
                val = Unquote(val);
            }

            if (key == "scheme" || key == "name")
            {
                if (!val.empty()) pal.name = val;
            }
            else if (key == "variant")
            {
                pal.isDark = (val != "light");
            }
            else if (key.size() == 6 && key.rfind("base0", 0) == 0)
            {
                const char h = key[5];
                int idx = -1;
                if (h >= '0' && h <= '9') idx = h - '0';
                else if (h >= 'A' && h <= 'F') idx = 10 + (h - 'A');
                else if (h >= 'a' && h <= 'f') idx = 10 + (h - 'a');
                if (idx >= 0 && idx < 16)
                {
                    if (const auto rgb = ParseHexRgb(val))
                    {
                        pal.base[idx] = *rgb;
                        ++slotsFound;
                    }
                }
            }
        }

        if (slotsFound < 16)
        {
            return std::nullopt;
        }
        pal.isDark = IsColorDark(pal.base[0x00]);
        return pal;
    }

    std::vector<SystemFontInfo> EnumerateSystemFonts()
    {
        std::vector<SystemFontInfo> result;

        Microsoft::WRL::ComPtr<IDWriteFactory1> factory;
        if (FAILED(::DWriteCreateFactory(
                DWRITE_FACTORY_TYPE_SHARED,
                __uuidof(IDWriteFactory1),
                reinterpret_cast<IUnknown **>(factory.GetAddressOf()))) ||
            !factory)
        {
            return {
                { L"Cascadia Mono", true },
                { L"Consolas", true },
                { L"Courier New", true }
            };
        }

        Microsoft::WRL::ComPtr<IDWriteFontCollection> collection;
        if (FAILED(factory->GetSystemFontCollection(collection.GetAddressOf(), FALSE)) || !collection)
        {
            return {
                { L"Cascadia Mono", true },
                { L"Consolas", true },
                { L"Courier New", true }
            };
        }

        const UINT32 count = collection->GetFontFamilyCount();
        result.reserve(count);

        for (UINT32 i = 0; i < count; ++i)
        {
            Microsoft::WRL::ComPtr<IDWriteFontFamily> family;
            if (FAILED(collection->GetFontFamily(i, family.GetAddressOf())) || !family)
            {
                continue;
            }
            Microsoft::WRL::ComPtr<IDWriteLocalizedStrings> names;
            if (FAILED(family->GetFamilyNames(names.GetAddressOf())) || !names)
            {
                continue;
            }

            UINT32 index = 0;
            BOOL exists = FALSE;
            names->FindLocaleName(L"en-us", &index, &exists);
            if (!exists) index = 0;

            UINT32 len = 0;
            if (FAILED(names->GetStringLength(index, &len)) || len == 0)
            {
                continue;
            }
            std::wstring name(len + 1, L'\0');
            if (FAILED(names->GetString(index, name.data(), len + 1)))
            {
                continue;
            }
            name.resize(len);

            bool isMono = false;
            Microsoft::WRL::ComPtr<IDWriteFont> font;
            if (SUCCEEDED(family->GetFirstMatchingFont(
                    DWRITE_FONT_WEIGHT_NORMAL,
                    DWRITE_FONT_STRETCH_NORMAL,
                    DWRITE_FONT_STYLE_NORMAL,
                    font.GetAddressOf())) &&
                font)
            {
                Microsoft::WRL::ComPtr<IDWriteFont1> font1;
                if (SUCCEEDED(font.As(&font1)) && font1)
                {
                    isMono = (font1->IsMonospacedFont() != FALSE);
                }
            }

            result.push_back({ std::move(name), isMono });
        }

        std::sort(result.begin(), result.end(), [](const SystemFontInfo &a, const SystemFontInfo &b)
        {
            return _wcsicmp(a.familyName.c_str(), b.familyName.c_str()) < 0;
        });

        return result;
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
