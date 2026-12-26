#pragma once

#include <BECore/Utils/EnumUtils.h>
#include <cstdint>
#include <imgui.h>

namespace BECore {

    /// What the editor makes of Android's Back. Pass leaves it to the system, which quits
    CORE_ENUM(EditorBackAction, uint8_t, ClosePopup, AskToQuit, Pass)

    /// One press never loses an edit: it closes what lies on top, asks while something is unsaved, and only then passes
    [[nodiscard]] EditorBackAction DecideEditorBack(bool popupOpen, bool unsavedEdits);

    /// Asks the owner of the modal @p popup to close it, in this frame or the next one. ImGui closes no modal by itself, and one closed behind the back of
    /// its owner leaves the owner's state saying it is open
    void RequestBackDismiss(ImGuiID popup);

    /// Closes the popup on top as Back does: a modal that is drawn by asking its owner (RequestBackDismiss), anything else at once. Inside an ImGui frame;
    /// nothing with no popup open
    void DismissTopPopup();

    /// To be asked inside a BeginPopupModal block: true once, when Back asked to close this modal
    [[nodiscard]] bool TakeBackDismiss();

}  // namespace BECore
