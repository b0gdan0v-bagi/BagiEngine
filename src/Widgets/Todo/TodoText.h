#pragma once

#include <BECore/Control/JsonView.h>
#include <BECore/Text/Utf8.h>
#include <BECore/Types/Types.h>
#include <Widgets/Todo/TodoStoreTypes.h>
#include <initializer_list>

namespace BECore {

    /// The longest prefix of @p text within @p limit bytes that does not end inside a UTF-8 sequence
    [[nodiscard]] inline StringView CutTodoText(StringView text, size_t limit) {
        return Utf8::CutToBytes(text, limit);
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

    /// A string member read into @p out, cut at a character; a missing key or another type leaves @p out as it was
    void ReadTodoString(JsonView object, StringView key, String& out, size_t limit = kMaxTodoLabelBytes);

    /// `ReadTodoString` for a text shown on one line: it is one line (Utf8::OneLineText)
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

    [[nodiscard]] inline bool ContainsTodoString(const Vector<String>& list, StringView text) {
        for (const String& item : list) {
            if (item == text) {
                return true;
            }
        }
        return false;
    }

}  // namespace BECore
