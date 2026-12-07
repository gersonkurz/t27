#include "pch.h"
#include "FileLoader.h"

#include <algorithm>
#include <chrono>
#include <format>
#include <thread>
#include <vector>

#include "ILoader.h"

namespace T27
{
    namespace
    {
        constexpr size_t kChunkBytes = 4 * 1024 * 1024; // 4 MB streaming chunks

        bool IsValidUtf8(const uint8_t *data, size_t len) noexcept
        {
            size_t i = 0;
            while (i < len)
            {
                const uint8_t c = data[i];
                if (c < 0x80)
                {
                    ++i;
                }
                else if ((c & 0xE0) == 0xC0)
                {
                    if (i + 1 >= len) return true; // truncated at chunk boundary
                    if ((data[i + 1] & 0xC0) != 0x80 || c < 0xC2) return false;
                    i += 2;
                }
                else if ((c & 0xF0) == 0xE0)
                {
                    if (i + 2 >= len) return true;
                    if ((data[i + 1] & 0xC0) != 0x80 || (data[i + 2] & 0xC0) != 0x80) return false;
                    i += 3;
                }
                else if ((c & 0xF8) == 0xF0)
                {
                    if (i + 3 >= len) return true;
                    if ((data[i + 1] & 0xC0) != 0x80 || (data[i + 2] & 0xC0) != 0x80 || (data[i + 3] & 0xC0) != 0x80) return false;
                    i += 4;
                }
                else
                {
                    return false;
                }
            }
            return true;
        }

        Scintilla::EndOfLine DetectEol(std::string_view sample) noexcept
        {
            const size_t limit = std::min<size_t>(sample.size(), 65536);
            for (size_t i = 0; i < limit; ++i)
            {
                if (sample[i] == '\r')
                {
                    if (i + 1 < limit && sample[i + 1] == '\n')
                    {
                        return Scintilla::EndOfLine::CrLf;
                    }
                    return Scintilla::EndOfLine::Cr;
                }
                if (sample[i] == '\n')
                {
                    return Scintilla::EndOfLine::Lf;
                }
            }
            return Scintilla::EndOfLine::CrLf;
        }

        std::string Utf16ChunkToUtf8(const uint8_t *data, size_t byteLen, bool bigEndian)
        {
            const size_t wcharCount = byteLen / 2;
            if (wcharCount == 0)
            {
                return {};
            }
            std::wstring wide(wcharCount, L'\0');
            if (bigEndian)
            {
                for (size_t i = 0; i < wcharCount; ++i)
                {
                    wide[i] = static_cast<wchar_t>((static_cast<uint16_t>(data[i * 2]) << 8) | data[i * 2 + 1]);
                }
            }
            else
            {
                std::memcpy(wide.data(), data, wcharCount * 2);
            }

            const int utf8Len = ::WideCharToMultiByte(
                CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), nullptr, 0, nullptr, nullptr);
            if (utf8Len <= 0)
            {
                return {};
            }
            std::string out(static_cast<size_t>(utf8Len), '\0');
            ::WideCharToMultiByte(
                CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), out.data(), utf8Len, nullptr, nullptr);
            return out;
        }

        std::string AnsiChunkToUtf8(const uint8_t *data, size_t len)
        {
            if (len == 0)
            {
                return {};
            }
            const int wlen = ::MultiByteToWideChar(CP_ACP, 0, reinterpret_cast<const char *>(data), static_cast<int>(len), nullptr, 0);
            if (wlen <= 0)
            {
                return std::string(reinterpret_cast<const char *>(data), len);
            }
            std::wstring wide(static_cast<size_t>(wlen), L'\0');
            ::MultiByteToWideChar(CP_ACP, 0, reinterpret_cast<const char *>(data), static_cast<int>(len), wide.data(), wlen);

            const int u8len = ::WideCharToMultiByte(CP_UTF8, 0, wide.data(), wlen, nullptr, 0, nullptr, nullptr);
            if (u8len <= 0)
            {
                return {};
            }
            std::string out(static_cast<size_t>(u8len), '\0');
            ::WideCharToMultiByte(CP_UTF8, 0, wide.data(), wlen, out.data(), u8len, nullptr, nullptr);
            return out;
        }

        bool WriteAll(HANDLE hFile, const void *buf, size_t len) noexcept
        {
            const auto *p = static_cast<const uint8_t *>(buf);
            size_t remaining = len;
            while (remaining > 0)
            {
                const DWORD toWrite = static_cast<DWORD>(std::min<size_t>(remaining, 16 * 1024 * 1024));
                DWORD written = 0;
                if (!::WriteFile(hFile, p, toWrite, &written, nullptr) || written != toWrite)
                {
                    return false;
                }
                p += written;
                remaining -= written;
            }
            return true;
        }
    }

    const char *EncodingDisplayName(TextEncoding enc) noexcept
    {
        switch (enc)
        {
        case TextEncoding::Utf8: return "UTF-8";
        case TextEncoding::Utf8Bom: return "UTF-8 BOM";
        case TextEncoding::Utf16Le: return "UTF-16 LE";
        case TextEncoding::Utf16Be: return "UTF-16 BE";
        case TextEncoding::Ansi: return "ANSI";
        default: return "UTF-8";
        }
    }

    const char *EolDisplayName(Scintilla::EndOfLine eol) noexcept
    {
        switch (eol)
        {
        case Scintilla::EndOfLine::CrLf: return "CRLF";
        case Scintilla::EndOfLine::Lf: return "LF";
        case Scintilla::EndOfLine::Cr: return "CR";
        default: return "CRLF";
        }
    }

    std::string FormatFileSize(uint64_t bytes)
    {
        if (bytes < 1024)
        {
            return std::format("{} B", bytes);
        }
        if (bytes < 1024ULL * 1024)
        {
            return std::format("{:.1f} KB", static_cast<double>(bytes) / 1024.0);
        }
        if (bytes < 1024ULL * 1024 * 1024)
        {
            return std::format("{:.1f} MB", static_cast<double>(bytes) / (1024.0 * 1024.0));
        }
        return std::format("{:.2f} GB", static_cast<double>(bytes) / (1024.0 * 1024.0 * 1024.0));
    }

    void LoadFileAsync(
        Scintilla::ScintillaCall &sci,
        std::wstring filePath,
        uint64_t largeFileThresholdBytes,
        std::shared_ptr<std::atomic<bool>> cancelFlag,
        std::function<void(uint64_t, uint64_t)> onProgress,
        std::function<void(FileLoadResult)> onComplete)
    {
        const auto startTime = std::chrono::steady_clock::now();

        HANDLE hFile = ::CreateFileW(
            filePath.c_str(),
            GENERIC_READ,
            FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
            nullptr,
            OPEN_EXISTING,
            FILE_FLAG_SEQUENTIAL_SCAN,
            nullptr);

        if (hFile == INVALID_HANDLE_VALUE)
        {
            FileLoadResult res{};
            res.success = false;
            res.errorMessage = std::format(L"Could not open file (Win32 error {})", ::GetLastError());
            if (onComplete)
            {
                onComplete(std::move(res));
            }
            return;
        }

        LARGE_INTEGER fileSizeLi{};
        if (!::GetFileSizeEx(hFile, &fileSizeLi))
        {
            ::CloseHandle(hFile);
            FileLoadResult res{};
            res.success = false;
            res.errorMessage = L"Could not query file size";
            if (onComplete)
            {
                onComplete(std::move(res));
            }
            return;
        }

        const uint64_t totalBytes = static_cast<uint64_t>(std::max<LONGLONG>(0, fileSizeLi.QuadPart));
        const bool isLarge = totalBytes >= largeFileThresholdBytes;

        // Allocate Scintilla ILoader on the UI thread.
        // For huge files, DocumentOption::StylesNone skips allocating the per-byte style buffer.
        const Scintilla::DocumentOption docOptions = isLarge
            ? (Scintilla::DocumentOption::StylesNone | Scintilla::DocumentOption::TextLarge)
            : Scintilla::DocumentOption::Default;

        void *rawLoader = sci.CreateLoader(static_cast<Scintilla::Position>(totalBytes), docOptions);
        auto *loader = static_cast<Scintilla::ILoader *>(rawLoader);
        if (!loader)
        {
            ::CloseHandle(hFile);
            FileLoadResult res{};
            res.success = false;
            res.errorMessage = L"Scintilla CreateLoader failed (out of memory)";
            if (onComplete)
            {
                onComplete(std::move(res));
            }
            return;
        }

        std::thread([hFile, loader, totalBytes, isLarge, startTime, cancelFlag = std::move(cancelFlag),
                     onProgress = std::move(onProgress), onComplete = std::move(onComplete)]() mutable
        {
            FileLoadResult result{};
            result.fileSizeBytes = totalBytes;
            result.largeFileMode = isLarge;

            std::vector<uint8_t> buffer(kChunkBytes);
            uint64_t bytesReadTotal = 0;
            bool firstChunk = true;
            bool failed = false;

            while (true)
            {
                if (cancelFlag && cancelFlag->load(std::memory_order_relaxed))
                {
                    failed = true;
                    result.errorMessage = L"Cancelled";
                    break;
                }

                DWORD bytesRead = 0;
                if (!::ReadFile(hFile, buffer.data(), static_cast<DWORD>(buffer.size()), &bytesRead, nullptr))
                {
                    failed = true;
                    result.errorMessage = std::format(L"ReadFile failed (Win32 error {})", ::GetLastError());
                    break;
                }
                if (bytesRead == 0)
                {
                    break;
                }

                const uint8_t *chunkPtr = buffer.data();
                size_t chunkLen = bytesRead;

                if (firstChunk)
                {
                    firstChunk = false;
                    if (chunkLen >= 3 && chunkPtr[0] == 0xEF && chunkPtr[1] == 0xBB && chunkPtr[2] == 0xBF)
                    {
                        result.encoding = TextEncoding::Utf8Bom;
                        chunkPtr += 3;
                        chunkLen -= 3;
                    }
                    else if (chunkLen >= 2 && chunkPtr[0] == 0xFF && chunkPtr[1] == 0xFE)
                    {
                        result.encoding = TextEncoding::Utf16Le;
                        chunkPtr += 2;
                        chunkLen -= 2;
                    }
                    else if (chunkLen >= 2 && chunkPtr[0] == 0xFE && chunkPtr[1] == 0xFF)
                    {
                        result.encoding = TextEncoding::Utf16Be;
                        chunkPtr += 2;
                        chunkLen -= 2;
                    }
                    else if (IsValidUtf8(chunkPtr, std::min<size_t>(chunkLen, 65536)))
                    {
                        result.encoding = TextEncoding::Utf8;
                    }
                    else
                    {
                        result.encoding = TextEncoding::Ansi;
                    }
                }

                int addStatus = 0;
                if (result.encoding == TextEncoding::Utf16Le || result.encoding == TextEncoding::Utf16Be)
                {
                    const std::string converted = Utf16ChunkToUtf8(chunkPtr, chunkLen, result.encoding == TextEncoding::Utf16Be);
                    if (bytesReadTotal == 0)
                    {
                        result.eol = DetectEol(converted);
                    }
                    if (!converted.empty())
                    {
                        addStatus = loader->AddData(converted.data(), static_cast<Scintilla::Position>(converted.size()));
                    }
                }
                else if (result.encoding == TextEncoding::Ansi && !isLarge)
                {
                    const std::string converted = AnsiChunkToUtf8(chunkPtr, chunkLen);
                    if (bytesReadTotal == 0)
                    {
                        result.eol = DetectEol(converted);
                    }
                    if (!converted.empty())
                    {
                        addStatus = loader->AddData(converted.data(), static_cast<Scintilla::Position>(converted.size()));
                    }
                }
                else
                {
                    if (bytesReadTotal == 0)
                    {
                        result.eol = DetectEol(std::string_view(reinterpret_cast<const char *>(chunkPtr), chunkLen));
                    }
                    if (chunkLen > 0)
                    {
                        addStatus = loader->AddData(reinterpret_cast<const char *>(chunkPtr), static_cast<Scintilla::Position>(chunkLen));
                    }
                }

                if (addStatus != 0)
                {
                    failed = true;
                    result.errorMessage = std::format(L"Scintilla ILoader::AddData failed (status {})", addStatus);
                    break;
                }

                bytesReadTotal += bytesRead;
                if (onProgress)
                {
                    onProgress(bytesReadTotal, totalBytes);
                }
            }

            ::CloseHandle(hFile);

            if (failed)
            {
                loader->Release();
                result.success = false;
            }
            else
            {
                result.docPointer = loader->ConvertToDocument();
                result.success = (result.docPointer != nullptr);
                if (!result.success)
                {
                    result.errorMessage = L"Scintilla ILoader::ConvertToDocument returned null";
                }
            }

            const auto endTime = std::chrono::steady_clock::now();
            result.elapsedMs = std::chrono::duration<double, std::milli>(endTime - startTime).count();

            if (onComplete)
            {
                onComplete(std::move(result));
            }
        }).detach();
    }

    bool SaveFileFromScintilla(
        Scintilla::ScintillaCall &sci,
        const std::wstring &filePath,
        TextEncoding encoding,
        std::wstring &errorOut)
    {
        HANDLE hFile = ::CreateFileW(
            filePath.c_str(),
            GENERIC_WRITE,
            0,
            nullptr,
            CREATE_ALWAYS,
            FILE_ATTRIBUTE_NORMAL,
            nullptr);

        if (hFile == INVALID_HANDLE_VALUE)
        {
            errorOut = std::format(L"Could not create file for writing (Win32 error {})", ::GetLastError());
            return false;
        }

        // Write BOM if required
        if (encoding == TextEncoding::Utf8Bom)
        {
            const uint8_t bom[3] = { 0xEF, 0xBB, 0xBF };
            if (!WriteAll(hFile, bom, 3))
            {
                ::CloseHandle(hFile);
                errorOut = L"Failed writing UTF-8 BOM";
                return false;
            }
        }
        else if (encoding == TextEncoding::Utf16Le)
        {
            const uint8_t bom[2] = { 0xFF, 0xFE };
            if (!WriteAll(hFile, bom, 2))
            {
                ::CloseHandle(hFile);
                errorOut = L"Failed writing UTF-16 LE BOM";
                return false;
            }
        }
        else if (encoding == TextEncoding::Utf16Be)
        {
            const uint8_t bom[2] = { 0xFE, 0xFF };
            if (!WriteAll(hFile, bom, 2))
            {
                ::CloseHandle(hFile);
                errorOut = L"Failed writing UTF-16 BE BOM";
                return false;
            }
        }

        const Scintilla::Position totalLen = sci.Length();
        Scintilla::Position offset = 0;

        while (offset < totalLen)
        {
            const Scintilla::Position chunkLen = std::min<Scintilla::Position>(totalLen - offset, static_cast<Scintilla::Position>(kChunkBytes));
            const char *ptr = static_cast<const char *>(sci.RangePointer(offset, chunkLen));
            if (!ptr)
            {
                ::CloseHandle(hFile);
                errorOut = L"Scintilla RangePointer returned null";
                return false;
            }

            if (encoding == TextEncoding::Utf16Le || encoding == TextEncoding::Utf16Be)
            {
                const int wlen = ::MultiByteToWideChar(CP_UTF8, 0, ptr, static_cast<int>(chunkLen), nullptr, 0);
                if (wlen > 0)
                {
                    std::wstring wide(static_cast<size_t>(wlen), L'\0');
                    ::MultiByteToWideChar(CP_UTF8, 0, ptr, static_cast<int>(chunkLen), wide.data(), wlen);
                    if (encoding == TextEncoding::Utf16Be)
                    {
                        for (wchar_t &ch : wide)
                        {
                            ch = static_cast<wchar_t>((ch >> 8) | (ch << 8));
                        }
                    }
                    if (!WriteAll(hFile, wide.data(), wide.size() * sizeof(wchar_t)))
                    {
                        ::CloseHandle(hFile);
                        errorOut = L"WriteFile failed";
                        return false;
                    }
                }
            }
            else
            {
                if (!WriteAll(hFile, ptr, static_cast<size_t>(chunkLen)))
                {
                    ::CloseHandle(hFile);
                    errorOut = L"WriteFile failed";
                    return false;
                }
            }

            offset += chunkLen;
        }

        ::CloseHandle(hFile);
        return true;
    }
}
