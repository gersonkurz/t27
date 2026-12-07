#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <string_view>

#include "ScintillaTypes.h"
#include "ScintillaCall.h"

namespace T27
{
    enum class TextEncoding
    {
        Utf8,
        Utf8Bom,
        Utf16Le,
        Utf16Be,
        Ansi
    };

    const char *EncodingDisplayName(TextEncoding enc) noexcept;
    const char *EolDisplayName(Scintilla::EndOfLine eol) noexcept;
    std::string FormatFileSize(uint64_t bytes);

    struct FileLoadResult
    {
        bool success = false;
        std::wstring errorMessage;
        void *docPointer = nullptr; // Owned by Scintilla once passed to SetDocPointer; caller must ReleaseDocument if unused.
        uint64_t fileSizeBytes = 0;
        TextEncoding encoding = TextEncoding::Utf8;
        Scintilla::EndOfLine eol = Scintilla::EndOfLine::CrLf;
        bool largeFileMode = false;
        double elapsedMs = 0.0;
    };

    // Starts async background loading of `filePath` via Scintilla's ILoader.
    // Must be called on the UI thread (calls CreateLoader on `sci`).
    // `onProgress` (optional) is invoked from background thread with (bytesRead, totalBytes).
    // `onComplete` is invoked from background thread; caller should marshal to UI thread via DispatcherQueue.
    void LoadFileAsync(
        Scintilla::ScintillaCall &sci,
        std::wstring filePath,
        uint64_t largeFileThresholdBytes,
        std::shared_ptr<std::atomic<bool>> cancelFlag,
        std::function<void(uint64_t, uint64_t)> onProgress,
        std::function<void(FileLoadResult)> onComplete);

    // Saves the Scintilla document to `filePath` using streaming chunks (no full-file copy).
    bool SaveFileFromScintilla(
        Scintilla::ScintillaCall &sci,
        const std::wstring &filePath,
        TextEncoding encoding,
        std::wstring &errorOut);
}
