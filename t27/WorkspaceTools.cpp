#include "pch.h"
#include "WorkspaceTools.h"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <regex>
#include <thread>
#include <vector>

namespace T27
{
    namespace
    {
        bool IsSkippedDir(const std::wstring &name) noexcept
        {
            return _wcsicmp(name.c_str(), L".git") == 0 ||
                   _wcsicmp(name.c_str(), L".vs") == 0 ||
                   _wcsicmp(name.c_str(), L"bin") == 0 ||
                   _wcsicmp(name.c_str(), L"temp") == 0 ||
                   _wcsicmp(name.c_str(), L"dist") == 0 ||
                   _wcsicmp(name.c_str(), L"obj") == 0 ||
                   _wcsicmp(name.c_str(), L"packages") == 0 ||
                   _wcsicmp(name.c_str(), L"Generated Files") == 0 ||
                   _wcsicmp(name.c_str(), L"node_modules") == 0;
        }

        std::string ToLowerAscii(std::string_view sv)
        {
            std::string out(sv);
            std::transform(out.begin(), out.end(), out.begin(), [](unsigned char c)
            {
                return static_cast<char>(std::tolower(c));
            });
            return out;
        }

        std::wstring Utf8ToWide(std::string_view sv)
        {
            if (sv.empty()) return {};
            const int len = ::MultiByteToWideChar(CP_UTF8, 0, sv.data(), static_cast<int>(sv.size()), nullptr, 0);
            if (len <= 0) return {};
            std::wstring out(static_cast<size_t>(len), L'\0');
            ::MultiByteToWideChar(CP_UTF8, 0, sv.data(), static_cast<int>(sv.size()), out.data(), len);
            return out;
        }
    }

    void FindInFilesAsync(
        std::wstring rootFolder,
        std::string needle,
        bool matchCase,
        std::shared_ptr<std::atomic<bool>> cancelFlag,
        std::function<void(SearchHit)> onHit,
        std::function<void(int totalHits, int filesScanned)> onDone)
    {
        std::thread([rootFolder = std::move(rootFolder),
                     needle = std::move(needle),
                     matchCase,
                     cancelFlag = std::move(cancelFlag),
                     onHit = std::move(onHit),
                     onDone = std::move(onDone)]()
        {
            int totalHits = 0;
            int filesScanned = 0;
            constexpr int kMaxHits = 2000;
            constexpr uintmax_t kMaxFileSize = 16ULL * 1024 * 1024;

            if (!needle.empty())
            {
                const std::string needleCmp = matchCase ? needle : ToLowerAscii(needle);
                std::error_code ec;
                std::filesystem::recursive_directory_iterator it(
                    std::filesystem::path(rootFolder),
                    std::filesystem::directory_options::skip_permission_denied,
                    ec);
                std::filesystem::recursive_directory_iterator end;

                for (; it != end && totalHits < kMaxHits; it.increment(ec))
                {
                    if (ec)
                    {
                        ec.clear();
                        continue;
                    }
                    if (cancelFlag && cancelFlag->load(std::memory_order_relaxed))
                    {
                        break;
                    }

                    const auto &entry = *it;
                    if (entry.is_directory(ec))
                    {
                        if (IsSkippedDir(entry.path().filename().wstring()))
                        {
                            it.disable_recursion_pending();
                        }
                        continue;
                    }
                    if (!entry.is_regular_file(ec))
                    {
                        continue;
                    }
                    const auto fsize = entry.file_size(ec);
                    if (ec || fsize == 0 || fsize > kMaxFileSize)
                    {
                        continue;
                    }

                    std::ifstream in(entry.path(), std::ios::binary);
                    if (!in)
                    {
                        continue;
                    }

                    // Quick binary check on first 1 KB
                    char probe[1024];
                    in.read(probe, sizeof(probe));
                    const std::streamsize probeLen = in.gcount();
                    bool isBinary = false;
                    for (std::streamsize i = 0; i < probeLen; ++i)
                    {
                        if (probe[i] == '\0')
                        {
                            isBinary = true;
                            break;
                        }
                    }
                    if (isBinary)
                    {
                        continue;
                    }

                    in.clear();
                    in.seekg(0);
                    ++filesScanned;

                    std::string line;
                    int lineNum = 0;
                    while (std::getline(in, line) && totalHits < kMaxHits)
                    {
                        ++lineNum;
                        if (!line.empty() && line.back() == '\r')
                        {
                            line.pop_back();
                        }
                        const bool found = matchCase
                            ? (line.find(needleCmp) != std::string::npos)
                            : (ToLowerAscii(line).find(needleCmp) != std::string::npos);

                        if (found)
                        {
                            ++totalHits;
                            std::string preview = line.size() > 160 ? line.substr(0, 160) : line;
                            if (onHit)
                            {
                                onHit({ entry.path().wstring(), lineNum, std::move(preview) });
                            }
                        }
                    }
                }
            }

            if (onDone)
            {
                onDone(totalHits, filesScanned);
            }
        }).detach();
    }

    void RunCommandAsync(
        std::wstring command,
        std::wstring workingDir,
        std::shared_ptr<std::atomic<bool>> cancelFlag,
        std::function<void(std::string)> onLine,
        std::function<void(DWORD exitCode)> onDone)
    {
        std::thread([command = std::move(command),
                     workingDir = std::move(workingDir),
                     cancelFlag = std::move(cancelFlag),
                     onLine = std::move(onLine),
                     onDone = std::move(onDone)]()
        {
            SECURITY_ATTRIBUTES sa{};
            sa.nLength = sizeof(sa);
            sa.bInheritHandle = TRUE;

            HANDLE hRead = nullptr;
            HANDLE hWrite = nullptr;
            if (!::CreatePipe(&hRead, &hWrite, &sa, 0))
            {
                if (onLine) onLine("ERROR: CreatePipe failed");
                if (onDone) onDone(1);
                return;
            }
            ::SetHandleInformation(hRead, HANDLE_FLAG_INHERIT, 0);

            STARTUPINFOW si{};
            si.cb = sizeof(si);
            si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
            si.wShowWindow = SW_HIDE;
            si.hStdOutput = hWrite;
            si.hStdError = hWrite;
            si.hStdInput = nullptr;

            PROCESS_INFORMATION pi{};
            std::wstring cmdLine = L"cmd.exe /c " + command;
            const LPCWSTR cwdPtr = workingDir.empty() ? nullptr : workingDir.c_str();

            const BOOL ok = ::CreateProcessW(
                nullptr,
                cmdLine.data(),
                nullptr,
                nullptr,
                TRUE,
                CREATE_NO_WINDOW,
                nullptr,
                cwdPtr,
                &si,
                &pi);

            ::CloseHandle(hWrite);

            if (!ok)
            {
                ::CloseHandle(hRead);
                if (onLine) onLine("ERROR: Could not start cmd.exe");
                if (onDone) onDone(1);
                return;
            }

            std::string pending;
            char buf[4096];
            DWORD readBytes = 0;
            while (::ReadFile(hRead, buf, sizeof(buf), &readBytes, nullptr) && readBytes > 0)
            {
                if (cancelFlag && cancelFlag->load(std::memory_order_relaxed))
                {
                    ::TerminateProcess(pi.hProcess, 1);
                    break;
                }
                pending.append(buf, readBytes);
                size_t nl = 0;
                while ((nl = pending.find('\n')) != std::string::npos)
                {
                    std::string line = pending.substr(0, nl);
                    if (!line.empty() && line.back() == '\r')
                    {
                        line.pop_back();
                    }
                    if (onLine)
                    {
                        onLine(std::move(line));
                    }
                    pending.erase(0, nl + 1);
                }
            }
            if (!pending.empty() && onLine)
            {
                if (pending.back() == '\r') pending.pop_back();
                onLine(std::move(pending));
            }

            ::CloseHandle(hRead);
            ::WaitForSingleObject(pi.hProcess, 5000);
            DWORD exitCode = 0;
            ::GetExitCodeProcess(pi.hProcess, &exitCode);
            ::CloseHandle(pi.hThread);
            ::CloseHandle(pi.hProcess);

            if (onDone)
            {
                onDone(exitCode);
            }
        }).detach();
    }

    std::optional<ErrorLocation> ParseErrorLocation(std::string_view line, const std::wstring &baseDir)
    {
        // Match MSVC: `path(123)` or `path(123,45)`
        static const std::regex msvcRe(R"(^\s*([A-Za-z]:[^(:]+|[^(:]+)\((\d+)(?:,\d+)?\)\s*:)");
        // Match GCC/Clang/Rust/just: `path:123:` or `path:123:45:`
        static const std::regex unixRe(R"(^\s*([A-Za-z]:[^:]+|[^:\s]+):(\d+)(?::\d+)?\s*:)");

        const std::string s(line);
        std::smatch m;
        std::string rawPath;
        int lineNum = 0;

        if (std::regex_search(s, m, msvcRe))
        {
            rawPath = m[1].str();
            lineNum = std::stoi(m[2].str());
        }
        else if (std::regex_search(s, m, unixRe))
        {
            rawPath = m[1].str();
            lineNum = std::stoi(m[2].str());
        }
        else
        {
            return std::nullopt;
        }

        if (lineNum <= 0)
        {
            return std::nullopt;
        }

        std::filesystem::path p(Utf8ToWide(rawPath));
        if (p.is_relative() && !baseDir.empty())
        {
            p = std::filesystem::path(baseDir) / p;
        }
        std::error_code ec;
        if (std::filesystem::exists(p, ec))
        {
            return ErrorLocation{ p.lexically_normal().wstring(), lineNum };
        }
        return std::nullopt;
    }
}
