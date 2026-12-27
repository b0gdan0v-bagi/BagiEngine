#include "EditorLeaveQuestion.h"

#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Time/FrameDemand.h>
#include <BECore/Widgets/EditorDocuments.h>
#include <Widgets/EditorLayout/EditorBack.h>
#include <Widgets/EditorLayout/PageLeaveGuard.h>
#include <Widgets/EditorLayout/PhoneWindowPlacement.h>
#include <Widgets/ImGuiTheme.h>
#include <imgui.h>
#include <imgui_internal.h>

namespace BECore {

    namespace {

        // "###" makes the id independent of the title
        constexpr const char* kPopupId = "Unsaved changes###quitUnsaved";
        // The width of the text, in the height of the font
        constexpr float kWrapEm = 32.0f;
        constexpr size_t kMaxListedDocuments = 10;
        // A modal and a popup above it take a frame each; an owner that does not close by then loses its popup to the question
        constexpr int kMaxFramesForOtherPopups = 8;
        constexpr const char* kQuitText = "These have unsaved changes, which are lost unless saved:";
        constexpr const char* kSwitchText = "These have unsaved changes. The panels' changes are lost at the switch, the scene's go on into Play:";
        constexpr const char* kSaveFailedText = "Still not saved. During a Play, stop it first. Changes of one file in two editors are saved by neither: keep one of them. "
                                                "A failed write is in the log.";
        constexpr const char* kLostText = "These changed on disk, so their unsaved edits were dropped instead of saved:";

        void DrawIds(const Vector<String>& ids) {
            const size_t listed = eastl::min(ids.size(), kMaxListedDocuments);
            for (size_t index = 0; index < listed; ++index) {
                ImGui::BulletText("%s", ids[index].c_str());
            }
            if (listed < ids.size()) {
                ImGui::Text("and %zu more", ids.size() - listed);
            }
        }

        void DrawError(const char* text) {
            ImGui::PushStyleColor(ImGuiCol_Text, GetImGuiPalette().error);
            ImGui::TextUnformatted(text);
            ImGui::PopStyleColor();
        }

        Vector<String> ReadUnsavedIds() {
            return GetUnsavedEditIds(CoreManager::GetEditorDocuments(), CoreManager::GetSceneEditHistory().IsDirty());
        }

    }  // namespace

    bool IsTypingIntoField() {
        const ImGuiContext* const context = ImGui::GetCurrentContext();
        return context != nullptr && context->ActiveId != 0 && context->InputTextState.ID == context->ActiveId && context->ActiveIdHasBeenEditedBefore;
    }

    void EditorLeaveQuestion::Ask(EditorLeaveAction action) {
        if (_action) {
            return;
        }
        _action = action;
        _unsaved = ReadUnsavedIds();
        _lost.clear();
        _saveFailed = false;
        _framesBlocked = 0;
        // With frames on demand nothing else may ask for the frame that shows the question
        CoreManager::GetFrameDemand().Request();
    }

    Optional<EditorLeaveAnswer> EditorLeaveQuestion::Draw() {
        if (!_action) {
            return std::nullopt;
        }
        // Also after it was up: a modal that a panel opened over it replaced it
        if (!ImGui::IsPopupOpen(kPopupId)) {
            if (ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopup) && _framesBlocked < kMaxFramesForOtherPopups) {
                ++_framesBlocked;
                DismissTopPopup();
                return std::nullopt;
            }
            _framesBlocked = 0;
            ImGui::OpenPopup(kPopupId);
        }
        ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
        ConstrainNextPopup();
        if (!ImGui::BeginPopupModal(kPopupId, nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings)) {
            return std::nullopt;
        }
        const Optional<EditorLeaveAnswer> answer = DrawAnswers();
        ImGui::EndPopup();
        return answer;
    }

    Optional<EditorLeaveAnswer> EditorLeaveQuestion::DrawAnswers() {
        const EditorLeaveAction action = *_action;
        const bool switching = action == EditorLeaveAction::SwitchMode;
        ImGui::PushTextWrapPos(PhonePopupWrapPos(ImGui::GetFontSize() * kWrapEm));
        // Empty after a Save that left nothing unsaved but dropped edits
        if (!_unsaved.empty()) {
            ImGui::TextUnformatted(switching ? kSwitchText : kQuitText);
            DrawIds(_unsaved);
        }
        if (!_lost.empty()) {
            DrawError(kLostText);
            DrawIds(_lost);
        }
        if (_saveFailed) {
            DrawError(kSaveFailedText);
        }
        ImGui::PopTextWrapPos();

        Optional<EditorLeaveAnswer> answer;
        if (ImGui::Button("Save")) {
            EditorDocuments& documents = CoreManager::GetEditorDocuments();
            documents.SaveAll();
            _lost = documents.GetLost();
            _saveFailed = ShouldAskBeforeLeaving();
            if (!_saveFailed && _lost.empty()) {
                answer = EditorLeaveAnswer{action, false};
            } else {
                _unsaved = ReadUnsavedIds();
            }
        }
        ImGui::SameLine();
        if (ImGui::Button(switching ? "Don't Save" : "Discard")) {
            answer = EditorLeaveAnswer{action, true};
        }
        ImGui::SameLine();
        const bool cancel = ImGui::Button("Cancel") || TakeBackDismiss() || (ImGui::IsWindowFocused() && ImGui::IsKeyPressed(ImGuiKey_Escape, false));
        if (answer || cancel) {
            ImGui::CloseCurrentPopup();
            _action.reset();
        }
        return answer;
    }

}  // namespace BECore
