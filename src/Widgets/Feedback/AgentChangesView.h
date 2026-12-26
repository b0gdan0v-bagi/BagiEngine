#pragma once

#include <Widgets/PanelAssets/PanelSlots.h>

namespace BECore {

    /**
     * @brief The cards of AgentChanges on screen: one per card with its lines, warnings, Keep and Revert, and a block for the files that can only be kept
     *
     * Nothing is drawn while nothing is pending. A click on a line selects and reveals its node, or shows its file in Files. What a button or a line does is
     * carried out once every card is drawn, because Keep and Revert read the cards anew. A steady frame allocates nothing: every text is composed on the
     * stack. A frame in progress is required.
     */
    class AgentChangesView {
    public:
        /// Registers the slot `agentChanges` in @p slots, which must outlive this object: the cards take at most half of the height that is left there
        void Register(PanelSlots& slots);

        /// Draws the cards into the current window, scrolling within @p heightShare of the height that is left in it
        void Draw(float heightShare);

    private:
        PanelSlotHandle _slot;
    };

}  // namespace BECore
