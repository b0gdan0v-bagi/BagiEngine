#pragma once

#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <Widgets/Todo/TodoContext.h>
#include <cstddef>
#include <cstdint>

namespace BECore {

    /// What the compose field holds at most: `PanelInterpreter::kInputBufferSize - 1`, the shared buffer of a `PanelInput` less its terminator (`TerminalPanelAssetTest` pins it,
    /// so this header needs no ImGui)
    inline constexpr size_t kTerminalComposeMaxBytes = 2047;

    CORE_ENUM(ComposeInsert, uint8_t, Inserted, TooLong)

    /**
     * @brief What Send pastes: @p text without its trailing blanks, tabs, CR and LF
     *
     * A trailing line break must not reach a program that asked for no bracketed paste, where it would submit the line; a text of blanks only gives an empty view. The text before
     * the end is untouched, inner line breaks included. The view points into @p text.
     */
    [[nodiscard]] StringView TrimComposeText(StringView text);

    /**
     * @brief Appends @p piece to @p text, after one space unless the text is empty or already ends in a space, tab or line break
     *
     * `TooLong` when the result would pass @p maxBytes: the text is left alone, never cut (a path cut in the middle is a wrong path). An empty piece is `Inserted` and changes nothing.
     */
    ComposeInsert InsertIntoCompose(String& text, StringView piece, size_t maxBytes = kTerminalComposeMaxBytes);

    /**
     * @brief The editor context for the compose field: `BuildTodoContext` without the log tail
     *
     * The tail is up to 30 lines, which would fill the field, and an agent asks `editor_context` for it itself; the keys and their order are otherwise those of the Todo tab and
     * of that method, so the three cannot differ.
     */
    [[nodiscard]] String BuildComposeContext(TodoContextInput input, size_t maxBytes);

}  // namespace BECore
