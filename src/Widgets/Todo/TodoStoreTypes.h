#pragma once

#include <BECore/Types/Types.h>

namespace BECore {

    /// Bounds on what the store's answers may make the editor hold: the store is a remote service, its text is not trusted to be small
    inline constexpr size_t kMaxTodoEntries = 4000;
    inline constexpr size_t kMaxTodoAreas = 256;
    inline constexpr size_t kMaxTodoEvents = 500;
    inline constexpr size_t kMaxTodoTags = 32;
    inline constexpr size_t kMaxTodoLinks = 64;
    inline constexpr size_t kMaxTodoTagRows = 512;
    /// The longest id the editor makes for a new entry (the store's own ids are read as they come)
    inline constexpr size_t kMaxTodoIdBytes = 48;

    /// A body, a summary or a context document
    inline constexpr size_t kMaxTodoTextBytes = 64 * 1024;
    /// An id, a title, a status, a tag, a name: what one line of a list shows
    inline constexpr size_t kMaxTodoLabelBytes = 512;
    /// A node path or an asset path a `context` names: longer than a label, since a node's path runs through its ancestors
    inline constexpr size_t kMaxTodoContextPathBytes = 1024;
    /// The text of one history line, and of a refusal the panel shows
    inline constexpr size_t kMaxTodoEventTextBytes = 240;
    inline constexpr size_t kMaxTodoRefusalBytes = 300;

    /// An entry another entry waits for or blocks
    struct TodoLink {
        String id;
        String area;
        String status;
        String title;
    };

    /// The `status` of an entry put aside
    inline constexpr StringView kTodoEntryStatusDeferred = "deferred";

    /// One entry of the store as the Todo tab shows it; a field the store did not send is empty or zero
    struct TodoEntry {
        String id;
        String area;
        String title;
        String status;
        String statusNote;
        String statusDate;
        String priority;
        String branch;
        /// Who filed it, as the store says (a person's name, or `<area>@<host>` for an agent)
        String filedBy;
        String summary;
        String body;
        String updatedAt;
        /// The entry's `context` object as compact JSON text with sorted keys; empty when it has none
        String context;
        /// The `node` and the `asset` strings of `context`, kept apart so a filter needs no JSON; empty when absent
        String aboutNode;
        String aboutAsset;
        Vector<String> tags;
        Vector<TodoLink> blockedBy;
        Vector<TodoLink> blocks;
        int64_t version = 0;
        bool inbox = false;
        bool areaStopped = false;
    };

    struct TodoArea {
        String id;
        String title;
        bool stopped = false;
        bool held = false;
    };

    /// A tag the store has, with how many entries carry it (`entries`) and how many of those are not closed (`live`)
    struct TodoTag {
        String name;
        int64_t entries = 0;
        int64_t live = 0;
    };

    /// One line of an entry's history
    struct TodoEvent {
        String time;  ///< the store's timestamp up to the seconds
        String actor;
        String kind;
        String text;  ///< the scalars of the event's data as `key=value`, cut
    };

    /// What the editor files: the body `todo.py add` sends. An empty optional is left out of the request
    struct TodoNewEntry {
        String id;
        String area;
        String title;
        String body;
        String status;
        String priority;
        /// The `context` object as compact JSON text; empty or text that is no object is left out
        String context;
        Vector<String> tags;
        /// Tags the store does not know yet (the store refuses `tags` it does not have)
        Vector<String> newTags;
        bool inbox = false;
    };

}  // namespace BECore
