#pragma once

#include <BECore/Types/Types.h>
#include <BECore/Utils/FunctionRef.h>
#include <Widgets/Todo/TodoStoreTypes.h>

namespace BECore {

    /// What a typed tag list became: the tags the store has, and the ones it has not yet
    struct TodoTagSplit {
        Vector<String> tags;
        Vector<String> newTags;
    };

    /**
     * @brief The id of a new entry made from its title: lower-case ASCII letters and digits, a run of anything else one `-`, no `-` at
     * either end, at most kMaxTodoIdBytes (cut at a `-` where there is one). A title with no ASCII letter or digit gives
     * `entry-<fallbackSuffix>`: ids stay unique in the store for good, so the caller passes what makes this one its own.
     *
     * When @p isTaken says the id is used, `-2`, `-3`, ... is appended (the id stays within the limit). After a thousand taken ids the last one is
     * returned and the store has the last word.
     */
    [[nodiscard]] String MakeTodoEntryId(StringView title, StringView fallbackSuffix, FunctionRef<bool(StringView)> isTaken);

    /// A comma list as the person types it: trimmed, lower-cased (ASCII), empty and repeated items dropped, each at most
    /// kMaxTodoLabelBytes, at most kMaxTodoTags
    [[nodiscard]] Vector<String> SplitTodoTagText(StringView text);

    /// @p typed (from SplitTodoTagText) against the tags the store has; a known tag is written as the store spells it (ASCII case ignored)
    [[nodiscard]] TodoTagSplit ClassifyTodoTags(const Vector<String>& typed, const Vector<TodoTag>& knownTags);

    /// The area every checkout has
    inline constexpr StringView kTodoEngineArea = "engine";

    /// The area a new entry goes to when the person has not chosen: the one named like the active game (ASCII case ignored), else `engine`, else the
    /// first that is not stopped, else the first; empty with no area. A stopped area is never a default when another is there
    [[nodiscard]] String ChooseDefaultArea(const Vector<TodoArea>& areas, StringView gameName);

    /// What is wrong with @p entry as a sentence for the person, or empty when the store may be asked. Never quotes the text
    [[nodiscard]] String CheckTodoNewEntry(const TodoNewEntry& entry);

}  // namespace BECore
