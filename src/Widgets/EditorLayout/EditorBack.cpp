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

    void DismissTopPopup() {
        const ImGuiContext& context = *ImGui::GetCurrentContext();
        if (context.OpenPopupStack.Size == 0) {
            return;
        }
        const ImGuiPopupData& top = context.OpenPopupStack.back();
        // A modal whose owner draws it is closed by the owner, which has a state to clear; anything else is ImGui's alone
        const bool drawn = top.Window != nullptr && (top.Window->Active || top.Window->WasActive);
        if (drawn && (top.Window->Flags & ImGuiWindowFlags_Modal) != 0) {
            RequestBackDismiss(top.PopupId);
        } else {
            ImGui::ClosePopupToLevel(context.OpenPopupStack.Size - 1, true);
        }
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
