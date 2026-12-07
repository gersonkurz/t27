#include "pch.h"
#include "LexerRegistry.h"

#include <algorithm>
#include <cwctype>
#include <filesystem>

#include "ILexer.h"
#include "Lexilla.h"

namespace T27
{
    namespace
    {
        std::wstring ToLower(std::wstring_view s)
        {
            std::wstring out(s);
            std::transform(out.begin(), out.end(), out.begin(), [](wchar_t c)
            {
                return static_cast<wchar_t>(std::towlower(c));
            });
            return out;
        }
    }

    std::string DetectLexerForPath(std::wstring_view filePath)
    {
        if (filePath.empty())
        {
            return "null";
        }
        const std::filesystem::path p(filePath);
        const std::wstring filename = ToLower(p.filename().wstring());
        const std::wstring ext = ToLower(p.extension().wstring());

        if (filename == L"cmakelists.txt") return "cmake";
        if (filename == L"justfile" || filename == L"makefile") return "makefile";

        if (ext == L".c" || ext == L".cc" || ext == L".cpp" || ext == L".cxx" ||
            ext == L".h" || ext == L".hh" || ext == L".hpp" || ext == L".hxx" ||
            ext == L".inl" || ext == L".idl" || ext == L".cs" || ext == L".java" ||
            ext == L".js" || ext == L".ts" || ext == L".tsx" || ext == L".jsx")
        {
            return "cpp";
        }
        if (ext == L".rs") return "rust";
        if (ext == L".py" || ext == L".pyw") return "python";
        if (ext == L".json" || ext == L".jsonc") return "json";
        if (ext == L".yml" || ext == L".yaml") return "yaml";
        if (ext == L".md" || ext == L".markdown") return "markdown";
        if (ext == L".xml" || ext == L".xaml" || ext == L".vcxproj" || ext == L".props" ||
            ext == L".targets" || ext == L".slnx" || ext == L".manifest" || ext == L".svg")
        {
            return "xml";
        }
        if (ext == L".html" || ext == L".htm") return "hypertext";
        if (ext == L".css") return "css";
        if (ext == L".toml") return "toml";
        if (ext == L".ps1" || ext == L".psm1" || ext == L".psd1") return "powershell";
        if (ext == L".bat" || ext == L".cmd") return "batch";
        if (ext == L".sh" || ext == L".bash") return "bash";
        if (ext == L".sql") return "sql";
        if (ext == L".ini" || ext == L".cfg" || ext == L".properties") return "props";
        if (ext == L".diff" || ext == L".patch") return "diff";
        if (ext == L".lua") return "lua";
        if (ext == L".cmake") return "cmake";

        return "null";
    }

    std::string DisplayNameForLexer(std::string_view lexerName)
    {
        if (lexerName == "cpp") return "C++";
        if (lexerName == "rust") return "Rust";
        if (lexerName == "python") return "Python";
        if (lexerName == "json") return "JSON";
        if (lexerName == "yaml") return "YAML";
        if (lexerName == "markdown") return "Markdown";
        if (lexerName == "xml") return "XML";
        if (lexerName == "hypertext") return "HTML";
        if (lexerName == "css") return "CSS";
        if (lexerName == "toml") return "TOML";
        if (lexerName == "powershell") return "PowerShell";
        if (lexerName == "batch") return "Batch";
        if (lexerName == "bash") return "Bash";
        if (lexerName == "sql") return "SQL";
        if (lexerName == "props") return "Properties";
        if (lexerName == "diff") return "Diff";
        if (lexerName == "lua") return "Lua";
        if (lexerName == "cmake") return "CMake";
        if (lexerName == "makefile") return "Makefile";
        return "Plain Text";
    }

    void AttachLexer(Scintilla::ScintillaCall &sci, std::string_view lexerName)
    {
        const std::string name(lexerName.empty() ? "null" : lexerName);
        if (Scintilla::ILexer5 *lexer = CreateLexer(name.c_str()))
        {
            sci.SetILexer(lexer);
        }
        else if (Scintilla::ILexer5 *nullLexer = CreateLexer("null"))
        {
            sci.SetILexer(nullLexer);
        }

        if (name == "cpp")
        {
            sci.SetKeyWords(0,
                "alignas alignof auto bool break case catch char char8_t char16_t char32_t class const consteval "
                "constexpr constinit continue decltype default delete do double else enum explicit export extern "
                "false float for friend goto if inline int long mutable namespace new noexcept nullptr operator "
                "private protected public register return short signed sizeof static static_assert static_cast "
                "struct switch template this throw true try typedef typeid typename union unsigned using virtual "
                "void volatile while co_await co_return co_yield concept requires");
            sci.SetKeyWords(1,
                "uint8_t uint16_t uint32_t uint64_t int8_t int16_t int32_t int64_t size_t ptrdiff_t "
                "string string_view wstring wstring_view vector unique_ptr shared_ptr optional std");
        }
        else if (name == "python")
        {
            sci.SetKeyWords(0,
                "False None True and as assert async await break class continue def del elif else except finally "
                "for from global if import in is lambda nonlocal not or pass raise return try while with yield");
        }
        else if (name == "rust")
        {
            sci.SetKeyWords(0,
                "as async await break const continue crate dyn else enum extern false fn for if impl in let loop "
                "match mod move mut pub ref return self Self static struct super trait true type unsafe use where while");
            sci.SetKeyWords(1,
                "bool char f32 f64 i8 i16 i32 i64 i128 isize str u8 u16 u32 u64 u128 usize String Vec Option Result Box");
        }
        else if (name == "json")
        {
            sci.SetKeyWords(0, "true false null");
        }
        else if (name == "yaml")
        {
            sci.SetKeyWords(0, "true false yes no on off null");
        }
        else if (name == "toml")
        {
            sci.SetKeyWords(0, "true false");
        }
        else if (name == "powershell")
        {
            sci.SetKeyWords(0,
                "begin break catch class continue data do dynamicparam else elseif end enum exit filter finally for "
                "foreach from function hidden if in param process return switch throw trap try until using while");
        }
    }
}
