#pragma once

#include <BECore/Types/Types.h>
#include <Widgets/PanelAssets/PanelSlots.h>
#include <cstdint>

namespace BECore {

    class AgentChatPanelModel;

    /**
     * @brief The one drawer of `AgentChatPanel.xml` that the format cannot say: the transcript, the slot `agentChatTranscript`
     *
     * Owned by `AgentChatPanelModel`, which registers it in its `Initialize` and takes it back when it dies. It reads the session's strings as they are
     * (no copy per frame) and follows the newest line while the user has not scrolled up.
     */
    class AgentChatSlots {
    public:
        explicit AgentChatSlots(AgentChatPanelModel& model) : _model(model) {}

        void Register();

    private:
        void DrawTranscript();

        AgentChatPanelModel& _model;
        PanelSlotHandle _transcriptSlot;
        uint32_t _followedUserTurn = 0;  ///< the user message the view last jumped to the end for
    };

}  // namespace BECore
