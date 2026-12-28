#include "ConfigSessionView.h"

#include <BECore/Config/XmlDocument.h>
#include <Widgets/ConfigEditor/ConfigDocumentSession.h>
#include <Widgets/ImGuiTextInput.h>
#include <Widgets/ImGuiTheme.h>
#include <imgui.h>
#include <imgui_internal.h>

namespace BECore {

    void ConfigSessionView::Sync(ConfigDocumentSession& session) {
        if (_openCount == session.GetOpenCount() && _version == session.GetHistory().Version()) {
            return;
        }
        if (const ReflectedConfigDocument* document = session.GetDocument()) {
            // The headers name the types of the elements
            _objects.Prepare(*document);
        }
    }

    void ConfigSessionView::Draw(ConfigDocumentSession& session) {
        // A view that was not drawn in the frame before saw nothing of the item that has been active since, so it ends no gesture of another view's
        const int frame = ImGui::GetFrameCount();
        if (frame != _frame + 1) {
            _gesture = EditGesture{};
        }
        _frame = frame;
        // Asked ahead of the drawers, which record the edits of this frame
        if (_gesture.Ended(ImGui::GetActiveID())) {
            session.GetHistory().Seal();
        }
        Sync(session);
        if (const String& note = session.GetGeneratedNote(); !note.empty()) {
            ImGui::PushStyleColor(ImGuiCol_Text, GetImGuiPalette().warning);
            ImGui::TextWrapped("Not saved here: %s", note.c_str());
            ImGui::PopStyleColor();
        }
        if (ReflectedConfigDocument* const document = session.GetDocument()) {
            const uint64_t textCommits = GetTextCommitCount();
            _objects.Draw(*document);
            // A committed text is a whole edit; what the item held by now changes is not of it
            if (GetTextCommitCount() != textCommits) {
                session.GetHistory().Seal();
            }
        } else if (const XmlNode root = session.GetXmlRoot()) {
            _tree.Draw(root, session.GetStagedChanges(), [&session](const ConfigTextAddress& address, StringView value) { session.StageText(address, value); });
        }
        // The steps of this draw are what the drawers show already
        _openCount = session.GetOpenCount();
        _version = session.GetHistory().Version();
    }

}  // namespace BECore
