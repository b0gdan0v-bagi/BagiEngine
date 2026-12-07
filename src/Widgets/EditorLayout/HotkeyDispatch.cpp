#include "HotkeyDispatch.h"

#include <BECore/GameManager/CoreManager.h>
#include <BECore/Input/UIInput.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/EditorLayout/HotkeyMap.h>
#include <imgui.h>

namespace BECore {

    namespace {

        /// A field of the game is typed into: it holds the text focus and ImGui leaves the keys to the game
        bool GameFieldHasTheKeyboard() {
            return CoreManager::GetUIInput().GetTextInput().HasFocus() && !ImGui::GetIO().WantCaptureKeyboard;
        }

    }  // namespace

    void DispatchEditorHotkeys(const HotkeyMap& hotkeys) {
        if (ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel)) {
            return;
        }
        const bool busy = ImGui::GetIO().WantTextInput || GameFieldHasTheKeyboard() || ImGui::IsAnyItemActive();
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
