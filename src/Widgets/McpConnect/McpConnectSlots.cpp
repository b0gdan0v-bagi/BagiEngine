#include "McpConnectSlots.h"

#include <Widgets/EditorLayout/EditorPanelIds.h>
#include <imgui.h>

namespace BECore {

    namespace {

        constexpr StringView kSlotName = "mcpConnectFocus";

    }  // namespace

    void McpConnectSlots::Register() {
        _slot = PanelSlots::GetInstance().Register(kSlotName, [this] {
            if (_focusConsole) {
                _focusConsole = false;
                ImGui::SetWindowFocus(EditorPanelIds::kConsoleWindow);
            }
        });
    }

}  // namespace BECore
