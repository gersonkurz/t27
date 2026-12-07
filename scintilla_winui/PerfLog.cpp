#include "PerfLog.h"

#include <atomic>
#include <cstdio>
#include <filesystem>
#include <mutex>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

namespace ScintillaWinUI
{
    namespace
    {
        std::mutex g_logMutex;
        FILE *g_logFile = nullptr;
        std::atomic<bool> g_logEnabled{ false };
        std::chrono::steady_clock::time_point g_t0{};
    }

    void EnablePerfLog(const wchar_t *filePath) noexcept
    {
        if (!filePath || !*filePath)
        {
            return;
        }
        std::lock_guard lock(g_logMutex);
        if (g_logFile)
        {
            std::fclose(g_logFile);
            g_logFile = nullptr;
        }
        std::error_code ec;
        const std::filesystem::path p(filePath);
        if (p.has_parent_path())
        {
            std::filesystem::create_directories(p.parent_path(), ec);
        }
        g_logFile = _wfopen(filePath, L"w");
        if (g_logFile)
        {
            g_t0 = std::chrono::steady_clock::now();
            g_logEnabled.store(true, std::memory_order_release);
            std::fprintf(g_logFile, "# T27 Performance & Event Log\n");
            std::fflush(g_logFile);
        }
    }

    void ClosePerfLog() noexcept
    {
        std::lock_guard lock(g_logMutex);
        g_logEnabled.store(false, std::memory_order_release);
        if (g_logFile)
        {
            std::fflush(g_logFile);
            std::fclose(g_logFile);
            g_logFile = nullptr;
        }
    }

    bool IsPerfLogEnabled() noexcept
    {
        return g_logEnabled.load(std::memory_order_acquire);
    }

    void PerfLogf(const char *fmt, ...) noexcept
    {
        if (!IsPerfLogEnabled())
        {
            return;
        }
        char msg[1024];
        va_list args;
        va_start(args, fmt);
        std::vsnprintf(msg, sizeof(msg), fmt, args);
        va_end(args);

        const double ms = std::chrono::duration<double, std::milli>(
            std::chrono::steady_clock::now() - g_t0).count();
        const DWORD tid = ::GetCurrentThreadId();

        std::lock_guard lock(g_logMutex);
        if (g_logFile)
        {
            std::fprintf(g_logFile, "[+%10.3f ms][T%lu] %s\n", ms, static_cast<unsigned long>(tid), msg);
            std::fflush(g_logFile);
        }
    }
}
