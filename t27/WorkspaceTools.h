#pragma once

#include <atomic>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

namespace T27
{
    struct SearchHit
    {
        std::wstring filePath;
        int lineNumber = 1; // 1-based
        std::string preview;
    };

    struct ErrorLocation
    {
        std::wstring filePath;
        int lineNumber = 1; // 1-based
    };

    // Recursively searches UTF-8/ASCII text files under `rootFolder` on a background thread.
    // Skips common build/VCS directories and binary files.
    void FindInFilesAsync(
        std::wstring rootFolder,
        std::string needle,
        bool matchCase,
        std::shared_ptr<std::atomic<bool>> cancelFlag,
        std::function<void(SearchHit)> onHit,
        std::function<void(int totalHits, int filesScanned)> onDone);

    // Runs `command` via cmd.exe /c in `workingDir`, streaming stdout+stderr lines on a background thread.
    void RunCommandAsync(
        std::wstring command,
        std::wstring workingDir,
        std::shared_ptr<std::atomic<bool>> cancelFlag,
        std::function<void(std::string)> onLine,
        std::function<void(DWORD exitCode)> onDone);

    // Parses MSVC `path(line):` or GCC/Clang/Rust `path:line:` locations from a build output line.
    std::optional<ErrorLocation> ParseErrorLocation(std::string_view line, const std::wstring &baseDir);
}
