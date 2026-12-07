#pragma once

#include <cstdint>
#include <string>
#include <string_view>

#include "ScintillaTypes.h"
#include "Geometry.h"
#include "Platform.h"

namespace Scintilla::Internal
{
    // Interface implemented by the WinUI host window (ScintillaWinUI) and stored in WindowID.
    class IWinUIWindowHost
    {
    public:
        virtual ~IWinUIWindowHost() noexcept = default;

        virtual PRectangle GetHostClientRect() const noexcept = 0;
        virtual PRectangle GetHostPosition() const noexcept = 0;
        virtual int GetHostDpi() const noexcept = 0;
        virtual void InvalidateHostAll() noexcept = 0;
        virtual void InvalidateHostRect(PRectangle rc) noexcept = 0;
        virtual void SetHostCursor(Window::Cursor cursor) noexcept = 0;
    };

    inline IWinUIWindowHost *HostFromWindowID(WindowID wid) noexcept
    {
        return static_cast<IWinUIWindowHost *>(wid);
    }

    int DpiForWindowID(WindowID wid) noexcept;
    std::string UTF8FromWString(std::wstring_view wsv);
    int CodePageFromCharSet(Scintilla::CharacterSet characterSet, int documentCodePage) noexcept;
}
