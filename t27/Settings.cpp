#include "pch.h"
#include "Settings.h"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <format>
#include <fstream>
#include <shlobj.h>
#include <sstream>

namespace T27
{
    namespace
    {
        std::string Trim(std::string_view sv)
        {
            size_t start = 0;
            while (start < sv.size() && std::isspace(static_cast<unsigned char>(sv[start])))
            {
                ++start;
            }
            size_t end = sv.size();
            while (end > start && std::isspace(static_cast<unsigned char>(sv[end - 1])))
            {
                --end;
            }
            return std::string(sv.substr(start, end - start));
        }

        std::string Unquote(std::string s)
        {
            if (s.size() >= 2 && s.front() == '"' && s.back() == '"')
            {
                return s.substr(1, s.size() - 2);
            }
            return s;
        }

        std::wstring Utf8ToWide(std::string_view u8)
        {
            if (u8.empty()) return {};
            const int wlen = ::MultiByteToWideChar(CP_UTF8, 0, u8.data(), static_cast<int>(u8.size()), nullptr, 0);
            if (wlen <= 0) return {};
            std::wstring out(static_cast<size_t>(wlen), L'\0');
            ::MultiByteToWideChar(CP_UTF8, 0, u8.data(), static_cast<int>(u8.size()), out.data(), wlen);
            return out;
        }

        std::string WideToUtf8(std::wstring_view w)
        {
            if (w.empty()) return {};
            const int u8len = ::WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
            if (u8len <= 0) return {};
            std::string out(static_cast<size_t>(u8len), '\0');
            ::WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), out.data(), u8len, nullptr, nullptr);
            return out;
        }
    }

    void RecordRecentFile(AppSettings &settings, const std::wstring &filePath, size_t maxEntries)
    {
        if (filePath.empty())
        {
            return;
        }
        auto &list = settings.recentFiles;
        list.erase(
            std::remove_if(list.begin(), list.end(), [&](const std::wstring &existing)
            {
                return _wcsicmp(existing.c_str(), filePath.c_str()) == 0;
            }),
            list.end());
        list.insert(list.begin(), filePath);
        if (list.size() > maxEntries)
        {
            list.resize(maxEntries);
        }
    }

    std::wstring GetSettingsFilePath()
    {
        PWSTR appData = nullptr;
        std::filesystem::path dir;
        if (SUCCEEDED(::SHGetKnownFolderPath(FOLDERID_RoamingAppData, 0, nullptr, &appData)) && appData)
        {
            dir = std::filesystem::path(appData) / L"T27";
            ::CoTaskMemFree(appData);
        }
        else
        {
            dir = std::filesystem::current_path();
        }
        return (dir / L"settings.toml").wstring();
    }

    AppSettings LoadSettings()
    {
        AppSettings s{};
        const std::filesystem::path settingsPath(GetSettingsFilePath());
        std::ifstream in(settingsPath);
        if (!in)
        {
            return s;
        }

        std::string line;
        while (std::getline(in, line))
        {
            const auto hashPos = line.find('#');
            if (hashPos != std::string::npos)
            {
                line.erase(hashPos);
            }
            const auto eqPos = line.find('=');
            if (eqPos == std::string::npos)
            {
                continue;
            }
            const std::string key = Trim(std::string_view(line).substr(0, eqPos));
            const std::string val = Trim(std::string_view(line).substr(eqPos + 1));

            try
            {
                if (key == "theme") s.themeId = Unquote(val);
                else if (key == "custom_theme_path") s.customThemePath = Utf8ToWide(Unquote(val));
                else if (key == "font_family") s.fontFamily = Unquote(val);
                else if (key == "font_size") s.fontSizePt = std::clamp(std::stoi(val), 6, 48);
                else if (key == "tab_width") s.tabWidth = std::clamp(std::stoi(val), 1, 16);
                else if (key == "use_spaces") s.useSpaces = (val == "true");
                else if (key == "word_wrap") s.wordWrap = (val == "true");
                else if (key == "output_dock_right") s.outputDockRight = (val == "true");
                else if (key == "large_file_threshold_mb") s.largeFileThresholdMB = std::clamp<uint64_t>(std::stoull(val), 1, 4096);
                else if (key == "recent_file")
                {
                    const std::wstring path = Utf8ToWide(Unquote(val));
                    if (!path.empty())
                    {
                        s.recentFiles.push_back(path);
                    }
                }
            }
            catch (...)
            {
                // Ignore malformed values and keep defaults.
            }
        }
        return s;
    }

    bool SaveSettings(const AppSettings &s)
    {
        const std::filesystem::path path(GetSettingsFilePath());
        std::error_code ec;
        std::filesystem::create_directories(path.parent_path(), ec);

        std::ofstream out(path, std::ios::trunc);
        if (!out)
        {
            return false;
        }

        out << "# T27 Editor Configuration (TOML)\n";
        out << "[editor]\n";
        out << std::format("theme = \"{}\"\n", s.themeId);
        if (!s.customThemePath.empty())
        {
            out << std::format("custom_theme_path = \"{}\"\n", WideToUtf8(s.customThemePath));
        }
        out << std::format("font_family = \"{}\"\n", s.fontFamily);
        out << std::format("font_size = {}\n", s.fontSizePt);
        out << std::format("tab_width = {}\n", s.tabWidth);
        out << std::format("use_spaces = {}\n", s.useSpaces ? "true" : "false");
        out << std::format("word_wrap = {}\n", s.wordWrap ? "true" : "false");
        out << std::format("output_dock_right = {}\n", s.outputDockRight ? "true" : "false");
        out << std::format("large_file_threshold_mb = {}\n", s.largeFileThresholdMB);
        if (!s.recentFiles.empty())
        {
            out << "\n[recent]\n";
            for (const auto &rf : s.recentFiles)
            {
                out << std::format("recent_file = \"{}\"\n", WideToUtf8(rf));
            }
        }
        return out.good();
    }
}
