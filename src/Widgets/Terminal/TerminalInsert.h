#pragma once

#include <BECore/Types/Types.h>
#include <Widgets/Todo/TodoContext.h>
#include <cstddef>

namespace BECore {

    /// How long the context of the Editor context button may be: it is pasted for the person to read in the program, so it stays a few lines, and the log tail
    /// (up to 30 lines) would fill it
    inline constexpr size_t kTerminalInsertContextMaxBytes = 2047;

    /**
     * @brief The editor context the Editor context button pastes: `BuildTodoContext` without the log tail
     *
     * An agent asks `editor_context` for the tail itself; the keys and their order are otherwise those of the Todo tab and of that method, so the three
     * cannot differ.
     */
    [[nodiscard]] String BuildInsertContext(TodoContextInput input, size_t maxBytes);

}  // namespace BECore
