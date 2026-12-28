#pragma once

#include <BECore/Control/JsonWriter.h>
#include <Widgets/Todo/TodoStoreTypes.h>
#include <expected>

namespace BECore {

    /**
     * @brief The rows of a list the store answered, and what was left out
     *
     * @c dropped counts the rows a wrong type of `id` or `title` (or of a row that is no object) removed; @c capped is set when the list had
     * more rows than the cap and the rest was ignored. Both are also one warning in the log, so a store that changes its shape is noticed.
     */
    template <typename T>
    struct TodoRows {
        Vector<T> rows;
        uint32_t dropped = 0;
        bool capped = false;
    };

    /// The readers take the text of an answer as it came (a UTF-8 byte order mark is skipped). The error is a sentence for the panel: the text
    /// is no JSON, or no list. A key this build does not know is ignored; a missing optional key is its default; a text is cut at a character
    /// boundary.
    [[nodiscard]] std::expected<TodoRows<TodoEntry>, String> ParseTodoEntries(StringView text);

    /// One entry (`GET /entries/<id>`); the same rules, and an object without a usable `id` and `title` is an error
    [[nodiscard]] std::expected<TodoEntry, String> ParseTodoEntry(StringView text);

    [[nodiscard]] std::expected<TodoRows<TodoArea>, String> ParseTodoAreas(StringView text);

    /// `GET /tags`: a row needs a non-empty string `name`; `entries` and `live` are counts (0 when missing or of another type)
    [[nodiscard]] std::expected<TodoRows<TodoTag>, String> ParseTodoTags(StringView text);

    /// The history of an entry; a row needs a string `kind`
    [[nodiscard]] std::expected<TodoRows<TodoEvent>, String> ParseTodoEvents(StringView text);

    /// The `detail` of an error answer as one printable line (a validation error lists the `msg` of each problem), at most
    /// kMaxTodoRefusalBytes; empty when the answer holds none, so the caller names the HTTP status instead
    [[nodiscard]] String ParseTodoRefusal(StringView text);

    /// The body of `POST /entries`: an object with sorted keys in which an empty optional is an absent key and the context is an embedded
    /// object (text that is no JSON object is left out)
    [[nodiscard]] String WriteTodoNewEntry(const TodoNewEntry& entry);

    /// The same object into @p writer as the outbox file's row: with the members `refusal`, `store` and `sent` of the outbox when they are not
    /// empty or false, the keys staying sorted
    void WriteTodoNewEntryObject(JsonWriter& writer, const TodoNewEntry& entry, StringView refusal, StringView store = {}, bool sent = false);

    /// The inverse of WriteTodoNewEntry: the same keys, an unknown one ignored, a missing optional one empty, a text cut at its cap. A row needs
    /// a non-empty string `id` and a non-empty string `title`; the error is a sentence that never quotes the text
    [[nodiscard]] std::expected<TodoNewEntry, String> ParseTodoNewEntry(StringView text);

}  // namespace BECore
