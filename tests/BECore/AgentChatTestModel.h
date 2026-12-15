#pragma once

#include <BECore/Control/ControlService.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <Widgets/AgentChat/AgentChatPanelModel.h>
#include <Widgets/AgentChat/AgentChatSession.h>

namespace BECore::Tests {

    /// The Agent Chat panel's model over the session and the control service of a test: the widget makes its models itself and gives a test no way in.
    /// Start starts no process and no control API: it is told to the statics
    class AgentChatTestModel : public AgentChatPanelModel {
        BE_CLASS(AgentChatTestModel)
    public:
        AgentChatTestModel() {
            // Null outside the asset test: the type registry's tests make every creatable type
            if (session != nullptr) {
                AgentChatPanelServices services;
                services.session = session;
                services.control = service;
                services.controlStatus = [] { return controlStatus; };
                services.launchBridge = [](uint16_t port, String&) {
                    launchedPorts.push_back(port);
                    return true;
                };
                services.startControl = [] { ++controlStarts; };
                services.mcpStatus = [] { return mcpStatus; };
                services.startMcp = [] { ++mcpStarts; };
                services.stopMcp = [] { ++mcpStops; };
                services.loadSettings = []() -> std::expected<AgentChatSettings, String> {
                    AgentChatSettings settings;
                    settings.agent = AgentChatAgentKind::Sidecar;
                    return settings;
                };
                SetServices(std::move(services));
            }
        }

        inline static AgentChatSession* session = nullptr;
        inline static ControlService* service = nullptr;
        inline static ControlServerStatus controlStatus;
        inline static Vector<uint16_t> launchedPorts;
        inline static int controlStarts = 0;
        inline static ControlServerStatus mcpStatus;
        inline static int mcpStarts = 0;
        inline static int mcpStops = 0;
    };

}  // namespace BECore::Tests
