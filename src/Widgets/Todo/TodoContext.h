#pragma once

#include <BECore/Logger/LogHistory.h>
#include <BECore/Types/Types.h>
#include <Widgets/Todo/TodoStoreTypes.h>

namespace BECore {

    /// One text of the context: a node path, a scene name, a branch. Every text is cut to it
    inline constexpr size_t kMaxTodoContextTextBytes = 1024;
    /// The log lines that go with an entry
    inline constexpr size_t kMaxTodoContextLogLines = 30;

    /// What the editor knows when the person files an entry. An empty text is left out of the context
    struct TodoContextInput {
        String node;   ///< the primary selected node's `scene_tree` path
        String asset;  ///< the Asset Browser's selected asset, a virtual path
        String scene;
        String game;
        String branch;       ///< the engine checkout's branch
        String commit;       ///< and its commit
        String screenshot;   ///< the path of the last viewport capture: a local file, the picture itself is never sent
        Vector<String> log;  ///< the last lines of the log, oldest first
    };

    /**
     * @brief The compact JSON object (sorted keys) for TodoNewEntry::context, the keys `todo.py add --context-file` names.
     *
     * Bounded: every text is cut to kMaxTodoContextTextBytes, `log` keeps its last kMaxTodoContextLogLines lines of at most
     * kMaxTodoEventTextBytes bytes, a control character becomes a blank, and the whole stays within @p maxBytes (kMaxTodoTextBytes): when it
     * does not, the log is dropped from its oldest line first. Never holds the token or the picture's bytes: a caller passes none.
     */
    [[nodiscard]] String BuildTodoContext(const TodoContextInput& input, size_t maxBytes = kMaxTodoTextBytes);

    /**
     * @brief The last @p maxLines records of @p history that are not Debug, oldest first, as `<time> <LEVEL> <category>: <message>`.
     *
     * Each line is on one line (a control character is a blank) and at most kMaxTodoEventTextBytes bytes.
     */
    [[nodiscard]] Vector<String> FormatTodoLogTail(const LogHistory& history, size_t maxLines);

}  // namespace BECore
