#include "McpConnectSlots.h"

#include <imgui.h>

namespace BECore {

    namespace {

        constexpr StringView kSlotName = "mcpConnectFocus";
        constexpr const char* kConsoleWindow = "Console###Console";

    }  // namespace

    void McpConnectSlots::Register() {
        _slot = PanelSlots::GetInstance().Register(kSlotName, [this] {
            if (_focusConsole) {
                _focusConsole = false;
                ImGui::SetWindowFocus(kConsoleWindow);
            }
        });
    }

}  // namespace BECore
