#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace T27
{
    struct AppSettings
    {
        std::string themeId = "tomorrow-night";
        std::wstring customThemePath;
        std::string fontFamily = "Cascadia Mono";
        int fontSizePt = 11;
        int tabWidth = 4;
        bool useSpaces = true;
        bool wordWrap = false;
        bool outputDockRight = false;
        uint64_t largeFileThresholdMB = 50;
        std::vector<std::wstring> recentFiles;
    };

    void RecordRecentFile(AppSettings &settings, const std::wstring &filePath, size_t maxEntries = 15);

    std::wstring GetSettingsFilePath();
    AppSettings LoadSettings();
    bool SaveSettings(const AppSettings &settings);
}
