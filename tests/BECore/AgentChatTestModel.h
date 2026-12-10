#pragma once

#include <BECore/Control/ControlService.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <Widgets/AgentChat/AgentChatPanelModel.h>
#include <Widgets/AgentChat/AgentChatSession.h>

namespace BECore::Tests {

    /// The Agent Chat panel's model over the session and the control service of a test: the widget makes its models itself and gives a test no way in
    class AgentChatTestModel : public AgentChatPanelModel {
        BE_CLASS(AgentChatTestModel)
    public:
        AgentChatTestModel() {
            // Null outside the asset test: the type registry's tests make every creatable type
            if (session != nullptr) {
                SetServices({session, service});
            }
        }

        inline static AgentChatSession* session = nullptr;
        inline static ControlService* service = nullptr;
    };

}  // namespace BECore::Tests
