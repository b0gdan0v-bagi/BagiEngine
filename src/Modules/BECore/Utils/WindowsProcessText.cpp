#include "WindowsProcessText.h"

#include <BECore/File/Path.h>
#include <BECore/Utils/AsciiText.h>
#include <SDL3/SDL_platform_defines.h>

#if defined(SDL_PLATFORM_WINDOWS)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace BECore::WindowsProcessText {

    void AppendArgument(String& line, StringView argument) {
        if (!argument.empty() && argument.find_first_of(" \t\n\v\"") == StringView::npos) {
            if (!line.empty()) {
                line.push_back(' ');
            }
            line.append(argument.data(), argument.size());
            return;
        }
        AppendQuotedArgument(line, argument);
    }

    void AppendQuotedArgument(String& line, StringView argument) {
        if (!line.empty()) {
            line.push_back(' ');
        }
        // Backslashes count only in front of a quote
        line.push_back('"');
        size_t backslashes = 0;
        for (const char letter : argument) {
            if (letter == '\\') {
                ++backslashes;
                continue;
            }
            line.append(letter == '"' ? backslashes * 2 + 1 : backslashes, '\\');
            backslashes = 0;
            line.push_back(letter);
        }
        line.append(backslashes * 2, '\\');
        line.push_back('"');
    }

    bool IsBatchFile(StringView program) {
        while (!program.empty() && (program.back() == '.' || program.back() == ' ')) {
            program.remove_suffix(1);
        }
        const StringView extension = PathExtension(program);
        return AsciiText::EqualsIgnoreCase(extension, ".bat") || AsciiText::EqualsIgnoreCase(extension, ".cmd");
    }

    String BatchFileRefusal(StringView program) {
        return Format("cannot run {}: a batch file needs a shell; name the program it starts", program);
    }

#if defined(SDL_PLATFORM_WINDOWS)

    Vector<wchar_t> Wide(StringView text) {
        const int size = MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0);
        Vector<wchar_t> wide(static_cast<size_t>(size) + 1, L'\0');
        MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), wide.data(), size);
        return wide;
    }

    Vector<wchar_t> EnvironmentBlock(const Vector<String>& variables) {
        Vector<wchar_t> block;
        for (const String& variable : variables) {
            const Vector<wchar_t> wide = Wide(variable);
            block.insert(block.end(), wide.begin(), wide.end());
        }
        // A block ends with an empty entry, and one with no entry at all is two zeros
        block.insert(block.end(), block.empty() ? 2 : 1, L'\0');
        return block;
    }

#endif

}  // namespace BECore::WindowsProcessText
