#include "HotkeyDispatch.h"

#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/EditorLayout/HotkeyMap.h>
#include <imgui.h>

namespace BECore {

    void DispatchEditorHotkeys(const HotkeyMap& hotkeys) {
        if (ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel)) {
            return;
        }
        const bool busy = ImGui::GetIO().WantTextInput || ImGui::IsAnyItemActive();
        for (const EditorCommand& command : GetEditorCommands()) {
            if (command.idleOnly ? busy : !command.rebindable) {
                continue;
            }
            const Optional<KeyChord> chord = hotkeys.GetChord(command.id);
            const ImGuiInputFlags flags = command.repeats ? ImGuiInputFlags_RouteGlobal | ImGuiInputFlags_Repeat : ImGuiInputFlags_RouteGlobal;
            if (chord && ImGui::Shortcut(chord->ToImGui(), flags)) {
                EditorCommandEvent::Emit(command.id);
            }
        }
    }

}  // namespace BECore
