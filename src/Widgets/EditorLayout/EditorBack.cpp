#include "EditorBack.h"

#include <imgui_internal.h>

namespace BECore {

    namespace {

        struct DismissRequest {
            ImGuiID popup = 0;
            int frame = 0;
        };

        DismissRequest& Requested() {
            static DismissRequest request;
            return request;
        }

    }  // namespace

    EditorBackAction DecideEditorBack(bool popupOpen, bool unsavedEdits) {
        if (popupOpen) {
            return EditorBackAction::ClosePopup;
        }
        return unsavedEdits ? EditorBackAction::AskToQuit : EditorBackAction::Pass;
    }

    void RequestBackDismiss(ImGuiID popup) {
        Requested() = {popup, ImGui::GetFrameCount()};
    }

    bool TakeBackDismiss() {
        DismissRequest& request = Requested();
        // A request nobody took must not close the same popup when it is opened again later
        if (request.popup == 0 || ImGui::GetFrameCount() - request.frame > 1 || ImGui::GetCurrentWindowRead()->PopupId != request.popup) {
            return false;
        }
        request.popup = 0;
        return true;
    }

}  // namespace BECore
