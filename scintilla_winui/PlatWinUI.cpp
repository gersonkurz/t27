#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include "ScintillaTypes.h"
#include "Debugging.h"
#include "Geometry.h"
#include "Platform.h"
#include "UniConversion.h"
#include "PlatWinUI.h"

namespace Scintilla::Internal
{
    namespace
    {
        bool g_showAssertionPopUps = false;

        // Minimal stub ListBox for Milestone 1 (Milestone 2 replaces this with WinUI Popup + ListView).
        class ListBoxWinUIStub final : public ListBox
        {
            std::vector<std::string> items;
            int selected = -1;
            int visibleRows = 5;
            int aveCharWidth = 8;
            int lineHeight = 16;
            IListBoxDelegate *delegate = nullptr;

        public:
            void SetFont(const Font *) override {}
            void Create(Window &, int, Point, int lineHeight_, bool, Scintilla::Technology) override
            {
                lineHeight = lineHeight_ > 0 ? lineHeight_ : 16;
            }
            void SetAverageCharWidth(int width) override { aveCharWidth = width > 0 ? width : 8; }
            void SetVisibleRows(int rows) override { visibleRows = rows > 0 ? rows : 5; }
            int GetVisibleRows() const override { return visibleRows; }
            PRectangle GetDesiredRect() override
            {
                const int rows = static_cast<int>(items.size()) < visibleRows ? static_cast<int>(items.size()) : visibleRows;
                return PRectangle(0, 0, static_cast<XYPOSITION>(aveCharWidth * 20), static_cast<XYPOSITION>(rows * lineHeight));
            }
            int CaretFromEdge() override { return 4; }
            void Clear() noexcept override
            {
                items.clear();
                selected = -1;
            }
            void Append(char *s, int) override
            {
                if (s)
                {
                    items.emplace_back(s);
                }
            }
            int Length() override { return static_cast<int>(items.size()); }
            void Select(int n) override
            {
                if (n >= 0 && n < static_cast<int>(items.size()))
                {
                    selected = n;
                    if (delegate)
                    {
                        ListBoxEvent event(ListBoxEvent::EventType::selectionChange);
                        delegate->ListNotify(&event);
                    }
                }
                else
                {
                    selected = -1;
                }
            }
            int GetSelection() override { return selected; }
            int Find(const char *prefix) override
            {
                if (!prefix)
                {
                    return -1;
                }
                const size_t len = std::strlen(prefix);
                for (size_t i = 0; i < items.size(); ++i)
                {
                    if (items[i].compare(0, len, prefix) == 0)
                    {
                        return static_cast<int>(i);
                    }
                }
                return -1;
            }
            std::string GetValue(int n) override
            {
                if (n >= 0 && n < static_cast<int>(items.size()))
                {
                    return items[n];
                }
                return {};
            }
            void RegisterImage(int, const char *) override {}
            void RegisterRGBAImage(int, int, int, const unsigned char *) override {}
            void ClearRegisteredImages() override {}
            void SetDelegate(IListBoxDelegate *lbDelegate) override { delegate = lbDelegate; }
            void SetList(const char *list, char separator, char typesep) override
            {
                Clear();
                if (!list || !*list)
                {
                    return;
                }
                const char *start = list;
                while (true)
                {
                    const char *sep = std::strchr(start, separator);
                    const char *end = sep ? sep : start + std::strlen(start);
                    const char *typePos = static_cast<const char *>(std::memchr(start, typesep, static_cast<size_t>(end - start)));
                    const char *wordEnd = typePos ? typePos : end;
                    items.emplace_back(start, static_cast<size_t>(wordEnd - start));
                    if (!sep)
                    {
                        break;
                    }
                    start = sep + 1;
                }
            }
            void SetOptions(ListOptions) override {}
        };
    }

    int DpiForWindowID(WindowID wid) noexcept
    {
        if (const auto *host = HostFromWindowID(wid))
        {
            const int dpi = host->GetHostDpi();
            if (dpi > 0)
            {
                return dpi;
            }
        }
        return USER_DEFAULT_SCREEN_DPI;
    }

    std::string UTF8FromWString(std::wstring_view wsv)
    {
        if (wsv.empty())
        {
            return {};
        }
        const int len = ::WideCharToMultiByte(CP_UTF8, 0, wsv.data(), static_cast<int>(wsv.size()), nullptr, 0, nullptr, nullptr);
        if (len <= 0)
        {
            return {};
        }
        std::string out(static_cast<size_t>(len), '\0');
        ::WideCharToMultiByte(CP_UTF8, 0, wsv.data(), static_cast<int>(wsv.size()), out.data(), len, nullptr, nullptr);
        return out;
    }

    int CodePageFromCharSet(Scintilla::CharacterSet characterSet, int documentCodePage) noexcept
    {
        if (documentCodePage == CpUtf8)
        {
            return CpUtf8;
        }
        switch (characterSet)
        {
        case Scintilla::CharacterSet::ShiftJis: return 932;
        case Scintilla::CharacterSet::Hangul: return 949;
        case Scintilla::CharacterSet::GB2312: return 936;
        case Scintilla::CharacterSet::ChineseBig5: return 950;
        case Scintilla::CharacterSet::Greek: return 1253;
        case Scintilla::CharacterSet::Turkish: return 1254;
        case Scintilla::CharacterSet::Vietnamese: return 1258;
        case Scintilla::CharacterSet::Hebrew: return 1255;
        case Scintilla::CharacterSet::Arabic: return 1256;
        case Scintilla::CharacterSet::Baltic: return 1257;
        case Scintilla::CharacterSet::Russian: return 1251;
        case Scintilla::CharacterSet::Thai: return 874;
        case Scintilla::CharacterSet::EastEurope: return 1250;
        case Scintilla::CharacterSet::Ansi: return 1252;
        default:
            return documentCodePage ? documentCodePage : CP_ACP;
        }
    }

    // ---- Window ----

    Window::~Window() noexcept = default;

    void Window::Destroy() noexcept
    {
        wid = nullptr;
    }

    PRectangle Window::GetPosition() const
    {
        if (const auto *host = HostFromWindowID(wid))
        {
            return host->GetHostPosition();
        }
        return PRectangle();
    }

    void Window::SetPosition(PRectangle)
    {
    }

    void Window::SetPositionRelative(PRectangle, const Window *)
    {
    }

    PRectangle Window::GetClientPosition() const
    {
        if (const auto *host = HostFromWindowID(wid))
        {
            return host->GetHostClientRect();
        }
        return PRectangle();
    }

    void Window::Show(bool)
    {
    }

    void Window::InvalidateAll()
    {
        if (auto *host = HostFromWindowID(wid))
        {
            host->InvalidateHostAll();
        }
    }

    void Window::InvalidateRectangle(PRectangle rc)
    {
        if (auto *host = HostFromWindowID(wid))
        {
            host->InvalidateHostRect(rc);
        }
    }

    void Window::SetCursor(Cursor curs)
    {
        if (curs == cursorLast)
        {
            return;
        }
        cursorLast = curs;
        if (auto *host = HostFromWindowID(wid))
        {
            host->SetHostCursor(curs);
        }
    }

    PRectangle Window::GetMonitorRect(Point)
    {
        return GetPosition();
    }

    // ---- ListBox ----

    ListBox::ListBox() noexcept = default;
    ListBox::~ListBox() noexcept = default;

    std::unique_ptr<ListBox> ListBox::Allocate()
    {
        return std::make_unique<ListBoxWinUIStub>();
    }

    // ---- Menu ----

    Menu::Menu() noexcept : mid(nullptr) {}

    void Menu::CreatePopUp()
    {
        Destroy();
    }

    void Menu::Destroy() noexcept
    {
        mid = nullptr;
    }

    void Menu::Show(Point, const Window &)
    {
    }

    // ---- Platform ----

    namespace Platform
    {
        ColourRGBA Chrome()
        {
            return ColourRGBA::FromRGB(::GetSysColor(COLOR_3DFACE));
        }

        ColourRGBA ChromeHighlight()
        {
            return ColourRGBA::FromRGB(::GetSysColor(COLOR_3DHIGHLIGHT));
        }

        const char *DefaultFont()
        {
            return "Cascadia Mono";
        }

        int DefaultFontSize()
        {
            return 10;
        }

        unsigned int DoubleClickTime()
        {
            return ::GetDoubleClickTime();
        }

        void DebugDisplay(const char *s) noexcept
        {
            if (s)
            {
                ::OutputDebugStringA(s);
            }
        }

        void DebugPrintf(const char *format, ...) noexcept
        {
            char buffer[2048];
            va_list args;
            va_start(args, format);
            std::vsnprintf(buffer, sizeof(buffer), format, args);
            va_end(args);
            ::OutputDebugStringA(buffer);
        }

        bool ShowAssertionPopUps(bool assertionPopUps_) noexcept
        {
            const bool ret = g_showAssertionPopUps;
            g_showAssertionPopUps = assertionPopUps_;
            return ret;
        }

        void Assert(const char *c, const char *file, int line) noexcept
        {
            DebugPrintf("Assertion [%s] failed at %s %d\r\n", c, file, line);
            if (::IsDebuggerPresent())
            {
                __debugbreak();
            }
            std::abort();
        }
    }
}
