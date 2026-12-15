#pragma once

#include <BECore/Types/Types.h>
#include <Widgets/Todo/TodoStoreTypes.h>
#include <cstdint>

namespace BECore {

    /// The items of the status filter, in the order the combo shows them. The first matches every entry
    inline constexpr StringView kTodoStatusAny = "Any status";
    inline constexpr StringView kTodoStatusInbox = "Inbox";
    inline constexpr StringView kTodoStatusOpen = "Open";
    inline constexpr StringView kTodoStatusInProgress = "In progress";
    inline constexpr StringView kTodoStatusReview = "Review";
    inline constexpr StringView kTodoStatusDeferred = "Deferred";

    /// What the person asked the list to show; an empty `status`, `area` or `tag` means any
    struct TodoEntryQuery {
        /// Matched ASCII case-insensitively over id, title, summary, status note, tags and body, ignoring blanks at either end; the context is not searched
        String search;
        /// One of TodoStatusChoices()
        String status;
        String area;
        String tag;
        /// Only entries filed by the signed-in person
        bool mine = false;
        /// Only entries whose context names the selected node or the selected asset
        bool aboutHere = false;
    };

    /// What the editor knows of the person and of what they have selected
    struct TodoEntryFocus {
        /// The signed-in person's name, which the store keeps as `filedBy` of their entries
        String person;
        /// The primary selected node's path and the Asset Browser's selected asset; empty while unknown
        String node;
        String asset;
    };

    /// The indexes of the entries @p query lets through, in the order of @p entries
    [[nodiscard]] Vector<uint32_t> FilterTodoEntries(const Vector<TodoEntry>& entries, const TodoEntryQuery& query, const TodoEntryFocus& focus);

    /// The status filter's items, `kTodoStatus*` in order
    [[nodiscard]] Vector<String> TodoStatusChoices();

    /// Whether @p entry is in @p choice: `Inbox` is the entry's inbox flag, the others are its status; an unknown text matches nothing
    [[nodiscard]] bool StatusMatches(const TodoEntry& entry, StringView choice);

    /// The tags of @p entries, each once, sorted by bytes, at most `kMaxTodoTagRows`
    [[nodiscard]] Vector<String> CollectTodoTags(const Vector<TodoEntry>& entries);

    /// Whether the entry was filed by @p person: ASCII case-insensitive, and never for an empty name
    [[nodiscard]] bool IsTodoEntryMine(const TodoEntry& entry, StringView person);

    /// The card's facts line, `area · status date · priority P · branch · filed by X · version N`, with the parts the entry lacks left out
    [[nodiscard]] String FormatTodoEntryFacts(const TodoEntry& entry);

    /// The page of the web dashboard for an area, `<address>/app/roadmap?area=<area>` (no query for an empty area); empty when @p address fails
    /// CheckTodoAddress, so a token-less page is never opened on a host the sign-in would refuse
    [[nodiscard]] String MakeTodoDashboardUrl(StringView address, StringView area);

}  // namespace BECore
