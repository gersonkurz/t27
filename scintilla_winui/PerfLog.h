#pragma once

#include <chrono>
#include <cstdarg>
#include <string_view>

namespace ScintillaWinUI
{
    void EnablePerfLog(const wchar_t *filePath) noexcept;
    void ClosePerfLog() noexcept;
    bool IsPerfLogEnabled() noexcept;
    void PerfLogf(const char *fmt, ...) noexcept;

    struct PerfTimer
    {
        std::chrono::steady_clock::time_point start = std::chrono::steady_clock::now();

        double ElapsedMs() const noexcept
        {
            const auto now = std::chrono::steady_clock::now();
            return std::chrono::duration<double, std::milli>(now - start).count();
        }
    };
}
