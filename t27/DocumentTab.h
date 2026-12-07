#pragma once

#include <atomic>
#include <cstdint>
#include <memory>
#include <string>

#include <winrt/Microsoft.UI.Xaml.Controls.h>

#include "ScintillaControl.h"
#include "FileLoader.h"

namespace T27
{
    struct DocumentTab
    {
        winrt::Microsoft::UI::Xaml::Controls::TabViewItem tabItem{ nullptr };
        std::shared_ptr<ScintillaWinUI::ScintillaControl> editor;

        std::wstring filePath;
        std::wstring title = L"Untitled";
        std::string lexerName = "null";
        TextEncoding encoding = TextEncoding::Utf8;
        Scintilla::EndOfLine eol = Scintilla::EndOfLine::CrLf;
        uint64_t fileSizeBytes = 0;
        bool isDirty = false;
        bool largeFileMode = false;
        bool isLoading = false;
        bool isFiltered = false;
        int filteredVisibleLines = 0;
        std::shared_ptr<std::atomic<bool>> cancelLoad;
    };
}
