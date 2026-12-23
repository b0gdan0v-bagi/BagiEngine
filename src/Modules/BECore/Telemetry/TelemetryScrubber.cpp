#include "TelemetryScrubber.h"

#include <BECore/Utils/AsciiText.h>

namespace BECore {

    namespace {

        constexpr StringView kHomeMark = "~";
        constexpr StringView kTokenKey = "token=";
        constexpr StringView kTokenMark = "***";
        /// What ends the value of a token: in a URL, a query or a quoted text
        constexpr StringView kTokenEnds = " \t&\"'";

        void ReplaceAll(String& text, StringView what, StringView with) {
            for (size_t at = StringView(text).find(what); at != StringView::npos; at = StringView(text).find(what, at + with.size())) {
                text.replace(at, what.size(), with.data(), with.size());
            }
        }

        /// Replaces the end of @p text when it is a start of @p home that holds some of the folder's own name
        void ReplaceCutHome(String& text, StringView home) {
            const size_t name = home.find_last_of("/\\");
            const size_t shortest = name == StringView::npos ? 1 : name + 2;
            for (size_t length = std::min(home.size() - 1, text.size()); length >= shortest; --length) {
                if (StringView(text).ends_with(home.substr(0, length))) {
                    text.replace(text.size() - length, length, kHomeMark.data(), kHomeMark.size());
                    return;
                }
            }
        }

        void ReplaceHome(String& text, StringView home) {
            // Windows names the folder with backslashes, a Path of the engine with slashes, a JSON string with each backslash doubled
            String slashed(home.data(), home.size());
            ReplaceAll(slashed, "\\", "/");
            String escaped(home.data(), home.size());
            ReplaceAll(escaped, "\\", "\\\\");
            const Array<StringView, 3> spellings = {home, StringView(slashed), StringView(escaped)};
            for (const StringView spelling : spellings) {
                ReplaceAll(text, spelling, kHomeMark);
            }
            for (const StringView spelling : spellings) {
                ReplaceCutHome(text, spelling);
            }
        }

        size_t FindTokenKey(StringView text, size_t from) {
            for (size_t at = from; at + kTokenKey.size() <= text.size(); ++at) {
                if (AsciiText::StartsWithIgnoreCase(text.substr(at), kTokenKey)) {
                    return at;
                }
            }
            return StringView::npos;
        }

        /// Where the value of a token that begins at @p from ends
        size_t EndOfToken(StringView text, size_t from) {
            const size_t end = std::min(text.find_first_of(kTokenEnds, from), text.size());
            size_t backslashes = 0;
            while (end - backslashes > from && text[end - backslashes - 1] == '\\') {
                ++backslashes;
            }
            // The last of an odd run escapes the quote of a JSON string, which has to stay
            return end < text.size() && text[end] == '"' && backslashes % 2 == 1 ? end - 1 : end;
        }

    }  // namespace

    String ScrubTelemetryText(StringView text, StringView homeFolder) {
        String out(text.data(), text.size());
        while (homeFolder.ends_with('/') || homeFolder.ends_with('\\')) {
            homeFolder.remove_suffix(1);
        }
        // A home of one character is the root, which every path begins with
        if (homeFolder.size() > 1) {
            ReplaceHome(out, homeFolder);
        }
        for (size_t at = FindTokenKey(out, 0); at != StringView::npos; at = FindTokenKey(out, at)) {
            at += kTokenKey.size();
            out.replace(at, EndOfToken(out, at) - at, kTokenMark.data(), kTokenMark.size());
            at += kTokenMark.size();
        }
        return out;
    }

}  // namespace BECore
