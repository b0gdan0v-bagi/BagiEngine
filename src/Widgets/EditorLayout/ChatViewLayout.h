#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/Types/Types.h>
#include <imgui.h>

namespace BECore {

    /// A window's place in the Chat layout, in the units of the display
    struct ChatViewRect {
        ImVec2 pos;
        ImVec2 size;
    };

    /// Where the Chat layout puts the game's picture and the chat
    struct ChatViewSplit {
        ChatViewRect game;
        ChatViewRect chat;
    };

    /**
     * @brief Splits the area under the bar between the game and the chat
     *
     * On a display that is wider than tall, or square, the chat is a column on the right; on a tall one the game is on top and the chat below. The shape is the
     * display's and never the area's: a soft keyboard shrinks the area and must not flip the layout. When a tall display's area is too low for both, the chat
     * takes what it needs and the game what is left, which may be nothing.
     */
    [[nodiscard]] ChatViewSplit SplitChatView(ImVec2 displaySize, ImVec2 areaPos, ImVec2 areaSize);

    /// Whether the display is taller than wide, where the game is on top of the chat
    [[nodiscard]] bool IsChatViewStacked(ImVec2 displaySize);

    /// Whether the Chat layout draws with the Touch sizes: on a tall display, or one whose shorter side is a phone's
    [[nodiscard]] bool ChatViewUsesTouchSizes(ImVec2 displaySize);

    inline constexpr size_t kChatViewPanelCount = 2;

    /// The panels the Chat layout shows, of the docked ones
    [[nodiscard]] Span<const PoolString> GetChatViewPanels();

    [[nodiscard]] bool IsChatViewPanel(PoolString id);

}  // namespace BECore
