#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "ScintillaTypes.h"
#include "ScintillaCall.h"

namespace T27
{
    struct Base16Palette
    {
        std::string id;
        std::string name;
        bool isDark = true;
        uint32_t base[16]{}; // 0xRRGGBB for base00..base0F
    };

    struct SystemFontInfo
    {
        std::wstring familyName;
        bool isMonospace = false;
    };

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

    const std::vector<Base16Palette> &BuiltinThemes();
    const Base16Palette &FindThemeById(std::string_view id);

    // Parses a standard Base16 YAML palette file (scheme/author/base00..base0F).
    std::optional<Base16Palette> LoadBase16YamlFile(const std::wstring &filePath);

    // Enumerates installed DirectWrite font families, sorted alphabetically.
    std::vector<SystemFontInfo> EnumerateSystemFonts();

    // Apply Base16 palette to Scintilla chrome (default style, gutter, caret, selection, common syntax styles).
    void ApplyThemeToScintilla(
        Scintilla::ScintillaCall &sci,
        const Base16Palette &theme,
        std::string_view fontFamily,
        int fontSizePt,
        std::string_view lexerName);
}
