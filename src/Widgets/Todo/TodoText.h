#pragma once

#include <BECore/Control/JsonView.h>
#include <BECore/File/Path.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/FunctionRef.h>
#include <Widgets/Todo/TodoStoreTypes.h>
#include <initializer_list>

namespace BECore {

    /// The longest prefix of @p text within @p limit bytes that does not end inside a UTF-8 sequence
    [[nodiscard]] inline StringView CutTodoText(StringView text, size_t limit) {
        if (text.size() <= limit) {
            return text;
        }
        constexpr unsigned char kContinuationMask = 0xC0;
        constexpr unsigned char kContinuation = 0x80;
        size_t end = limit;
        while (end > 0 && (static_cast<unsigned char>(text[end]) & kContinuationMask) == kContinuation) {
            --end;
        }
        return text.substr(0, end);
    }

    /// @p text without a leading UTF-8 byte order mark: a JsonTape refuses the mark, and Notepad writes one into a file the person edited
    [[nodiscard]] inline StringView WithoutTodoBom(StringView text) {
        constexpr StringView kUtf8Bom = "\xEF\xBB\xBF";
        if (text.starts_with(kUtf8Bom)) {
            text.remove_prefix(kUtf8Bom.size());
        }
        return text;
    }

    /// @p symbol in lower case when it is an ASCII capital; the locale never matters to an id, a tag or a host
    [[nodiscard]] inline char LowerTodoAscii(char symbol) {
        return symbol >= 'A' && symbol <= 'Z' ? static_cast<char>(symbol - 'A' + 'a') : symbol;
    }

    [[nodiscard]] inline String UpperTodoAscii(StringView text) {
        String upper(text);
        for (char& symbol : upper) {
            if (symbol >= 'a' && symbol <= 'z') {
                symbol = static_cast<char>(symbol - 'a' + 'A');
            }
        }
        return upper;
    }

    /// @p text without the blanks (space, tab, line breaks) at either end
    [[nodiscard]] inline StringView TrimTodoText(StringView text) {
        const auto isBlank = [](char symbol) { return symbol == ' ' || symbol == '\t' || symbol == '\r' || symbol == '\n'; };
        while (!text.empty() && isBlank(text.front())) {
            text.remove_prefix(1);
        }
        while (!text.empty() && isBlank(text.back())) {
            text.remove_suffix(1);
        }
        return text;
    }

    /// @p text as one URL component: the unreserved characters of RFC 3986 stay and every other byte is `%XX`, so an id or an area cannot add a
    /// path segment, a query or a fragment
    [[nodiscard]] inline String PercentEncodeTodoText(StringView text) {
        constexpr StringView kHexDigits = "0123456789ABCDEF";
        constexpr unsigned kNibbleBits = 4;
        constexpr unsigned kNibbleMask = 0xF;
        String out;
        out.reserve(text.size());
        for (const char symbol : text) {
            const bool plain =
                (symbol >= 'a' && symbol <= 'z') || (symbol >= 'A' && symbol <= 'Z') || (symbol >= '0' && symbol <= '9') || symbol == '-' || symbol == '.' || symbol == '_' || symbol == '~';
            if (plain) {
                out.push_back(symbol);
                continue;
            }
            const unsigned byte = static_cast<unsigned char>(symbol);
            out.push_back('%');
            out.push_back(kHexDigits[byte >> kNibbleBits]);
            out.push_back(kHexDigits[byte & kNibbleMask]);
        }
        return out;
    }

    /// @p text cut at a character within @p limit bytes, each control character (C0, DEL) a blank, so a line stays one line. Trimming is the
    /// caller's
    [[nodiscard]] String OneLineTodoText(StringView text, size_t limit);

    /// A string member read into @p out, cut at a character; a missing key or another type leaves @p out as it was
    void ReadTodoString(JsonView object, StringView key, String& out, size_t limit = kMaxTodoLabelBytes);

    /// `ReadTodoString` for a text shown on one line: its control characters are blanks (OneLineTodoText)
    void ReadTodoLine(JsonView object, StringView key, String& out, size_t limit = kMaxTodoLabelBytes);

    /// The values of some environment variables and of the home ones, copied when made, so the lookup can hand out views
    class TodoEnvironment {
    public:
        explicit TodoEnvironment(std::initializer_list<StringView> names);

        /// Empty is unset
        [[nodiscard]] StringView operator()(StringView name) const;

    private:
        void Read(StringView name);

        HashMap<String, String> _values;
    };

    /// `$HOME`, else `$USERPROFILE`, from the value of an environment variable by name; empty when both are
    [[nodiscard]] StringView TodoHomeFolder(FunctionRef<StringView(StringView)> variable);

    /// @p path with a leading `~/` as the folder @p home; as written when it has none or @p home is empty
    [[nodiscard]] Path ExpandTodoHome(StringView path, StringView home);

    [[nodiscard]] inline bool ContainsTodoString(const Vector<String>& list, StringView text) {
        for (const String& item : list) {
            if (item == text) {
                return true;
            }
        }
        return false;
    }

}  // namespace BECore
