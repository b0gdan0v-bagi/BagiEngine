#include "ChatViewLayout.h"

#include <Widgets/EditorLayout/EditorPanelIds.h>
#include <imgui_internal.h>

namespace BECore {

    namespace {

        // The column of a wide display
        constexpr float kChatWidthShare = 0.35f;
        constexpr float kChatMinWidth = 360.0f;
        constexpr float kChatMaxWidth = 560.0f;
        // The rows of a tall display: under the minimum the chat's input and buttons leave the transcript no room
        constexpr float kStackedGameShare = 0.45f;
        constexpr float kStackedChatMinHeight = 280.0f;
        // A window narrower or lower than this is held in a hand
        constexpr float kTouchShorterSide = 600.0f;

    }  // namespace

    bool IsChatViewStacked(ImVec2 displaySize) {
        return displaySize.y > displaySize.x;
    }

    ChatViewSplit SplitChatView(ImVec2 displaySize, ImVec2 areaPos, ImVec2 areaSize) {
        ChatViewSplit split;
        if (IsChatViewStacked(displaySize)) {
            const float chatMin = eastl::min(kStackedChatMinHeight, areaSize.y);
            const float chatHeight = eastl::max(areaSize.y - ImFloor(areaSize.y * kStackedGameShare), chatMin);
            split.game = {areaPos, ImVec2(areaSize.x, areaSize.y - chatHeight)};
            split.chat = {ImVec2(areaPos.x, areaPos.y + split.game.size.y), ImVec2(areaSize.x, chatHeight)};
        } else {
            const float chatWidth = eastl::min(areaSize.x, eastl::clamp(ImFloor(areaSize.x * kChatWidthShare), kChatMinWidth, kChatMaxWidth));
            split.game = {areaPos, ImVec2(areaSize.x - chatWidth, areaSize.y)};
            split.chat = {ImVec2(areaPos.x + split.game.size.x, areaPos.y), ImVec2(chatWidth, areaSize.y)};
        }
        return split;
    }

    bool ChatViewUsesTouchSizes(ImVec2 displaySize) {
        return IsChatViewStacked(displaySize) || eastl::min(displaySize.x, displaySize.y) < kTouchShorterSide;
    }

    Span<const PoolString> GetChatViewPanels() {
        static const Array<PoolString, kChatViewPanelCount> panels = {EditorPanelIds::kViewport, EditorPanelIds::kAgentChat};
        return {panels.data(), panels.size()};
    }

    bool IsChatViewPanel(PoolString id) {
        for (const PoolString& panel : GetChatViewPanels()) {
            if (panel == id) {
                return true;
            }
        }
        return false;
    }

}  // namespace BECore
