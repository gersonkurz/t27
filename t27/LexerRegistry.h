#pragma once

#include <string>
#include <string_view>

#include "ScintillaTypes.h"
#include "ScintillaCall.h"

namespace T27
{
    // Returns Lexilla lexer name for a file path (e.g., "cpp", "python", "json", "null").
    std::string DetectLexerForPath(std::wstring_view filePath);

    // Returns human-readable display name for a Lexilla lexer name (e.g., "C++", "Python", "Plain Text").
    std::string DisplayNameForLexer(std::string_view lexerName);

    // Attaches the named Lexilla lexer and configures keywords on the Scintilla instance.
    void AttachLexer(Scintilla::ScintillaCall &sci, std::string_view lexerName);
}
