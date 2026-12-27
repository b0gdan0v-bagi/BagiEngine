#pragma once

#include <BECore/Types/Types.h>
#include <BECore/Utils/FunctionRef.h>
#include <Widgets/PanelAssets/PanelSlots.h>

namespace BECore {

    /**
     * @brief @p path cut in the middle with `...` to a text @p measure finds no wider than @p width, written into @p buffer unless it fits as it is
     *
     * The last segment with its slash stays whole while it fits; else only its end does. A cut falls between code points. @p buffer bounds the text too.
     */
    [[nodiscard]] StringView ShortenPathMiddle(StringView path, float width, Span<char> buffer, FunctionRef<float(StringView text)> measure);

    /**
     * @brief The cards of AgentChanges on screen: one per card with its lines, warnings, Keep and Revert, a block for the files that can only be kept, and above them Keep all
     * while more than one thing waits.
     * Below them what was kept without asking, with a button that empties that list, and above all the checkbox of that preference
     *
     * Nothing is drawn while nothing is pending or listed and the preference is off. A click on a line selects and reveals its node, or shows its file in Files. What a button or a line does is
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
