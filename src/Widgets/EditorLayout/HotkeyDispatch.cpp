#include "HotkeyDispatch.h"

#include <BECore/GameManager/CoreManager.h>
#include <BECore/Input/UIInput.h>
#include <Widgets/AppDocuments/AppDocuments.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/EditorLayout/EditorUndo.h>
#include <Widgets/EditorLayout/HotkeyMap.h>
#include <imgui.h>

namespace BECore {

    namespace {

        /// A field of the game is typed into: it holds the text focus and ImGui leaves the keys to the game
        bool GameFieldHasTheKeyboard() {
            return CoreManager::GetUIInput().GetTextInput().HasFocus() && !ImGui::GetIO().WantCaptureKeyboard;
        }

        /// The command the chord of @p command runs: Save Scene's saves what the person edits
        PoolString CommandOfChord(const EditorCommand& command) {
            if (command.id == EditorCommandIds::kSceneSave) {
                const IAppDocument* const document = AppDocuments::GetInstance().GetActive();
                if (document != nullptr && EditorUndoRegistry::GetInstance().IsTarget(*document)) {
                    return EditorCommandIds::kDocumentSave;
                }
            }
            return command.id;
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
                EditorCommandEvent::Emit(CommandOfChord(command));
            }
            if (command.extraChord && hotkeys.Find(*command.extraChord).Empty() && ImGui::Shortcut(command.extraChord->ToImGui(), flags)) {
                EditorCommandEvent::Emit(CommandOfChord(command));
            }
        }
    }

}  // namespace BECore
