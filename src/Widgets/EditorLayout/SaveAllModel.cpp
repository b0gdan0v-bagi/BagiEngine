#include "SaveAllModel.h"

#include <BECore/Control/ControlActivity.h>
#include <BECore/Control/ControlService.h>
#include <BECore/Edit/PlaySession.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/GameManager/CoreManager.h>
#include <EASTL/algorithm.h>
#include <Generated/SaveAllModel.gen.hpp>
#include <Widgets/Feedback/ToastEvents.h>
#include <Widgets/RemoteEditor/RemoteSessionRegistry.h>
#include <imgui.h>

namespace BECore {

    namespace {

        // Past these the tooltip and the toast count the rest
        constexpr size_t kMaxListedFiles = 10;
        constexpr size_t kMaxToastedFiles = 4;
        constexpr const char* kOpenSceneReason = "Open the scene to save it";

        bool IsAttached() {
            return RemoteSessionRegistry::GetInstance().GetRemote() != nullptr;
        }

        /// Why the scene and its node files are not saved for now
        const char* BlockedReason() {
            return IsAttached() ? "Detach from the attached program to save" : "Stop the app first to save";
        }

        /// Takes out of @p blocked the scenes that neither a Play nor an attached program blocks: they were left unsaved, so opening one is what saves it
        Vector<EditorDocumentState> TakeLeftScenes(Vector<EditorDocumentState>& blocked) {
            Vector<EditorDocumentState> scenes;
            if (IsAttached() || CoreManager::GetPlaySession().IsSaveBlocked()) {
                return scenes;
            }
            for (const EditorDocumentState& state : blocked) {
                if (state.kind == EditorDocumentKind::Scene) {
                    scenes.push_back(state);
                }
            }
            blocked.erase(eastl::remove_if(blocked.begin(), blocked.end(), [](const EditorDocumentState& state) { return state.kind == EditorDocumentKind::Scene; }), blocked.end());
            return scenes;
        }

        const String& FileName(const EditorDocumentState& state) {
            return state.path.empty() ? state.id : state.path;
        }

        /// Scenes share one file, so a left one goes by its name
        const String& SceneName(const EditorDocumentState& state) {
            return state.name;
        }

        /// A toast and a log line for the documents whose edits the save dropped, which no row shows as unsaved
        void WarnOfLostEdits(const Vector<String>& lost) {
            if (lost.empty()) {
                return;
            }
            String text = "Changed on disk, unsaved edits dropped: ";
            const size_t listed = eastl::min(lost.size(), kMaxToastedFiles);
            for (size_t i = 0; i < listed; ++i) {
                AppendFormat(text, "{}{}", i == 0 ? "" : ", ", lost[i]);
            }
            if (listed < lost.size()) {
                AppendFormat(text, " and {} more", lost.size() - listed);
            }
            LOG_WARNING("Save All: {}", text);
            EditorToastEvent::Emit(ToastLevel::Warning, text);
        }

        /// A heading and a file a line under it
        void AppendSection(String& text, StringView heading, const Vector<EditorDocumentState>& files, const String& (*nameOf)(const EditorDocumentState&) = &FileName) {
            if (files.empty()) {
                return;
            }
            if (!text.empty()) {
                text += '\n';
            }
            text.append(heading.data(), heading.size());
            const size_t listed = eastl::min(files.size(), kMaxListedFiles);
            for (size_t i = 0; i < listed; ++i) {
                AppendFormat(text, "\n  {}", nameOf(files[i]));
            }
            if (listed < files.size()) {
                AppendFormat(text, "\n  and {} more", files.size() - listed);
            }
        }

    }  // namespace

    TypedRef SaveAllModel::GetObject() {
        return TypedRef::Of(_view);
    }

    void SaveAllModel::Update() {
        const SceneEditHistory& history = CoreManager::GetSceneEditHistory();
        const Causes causes{
            .historyVersion = history.GetSteps().Version(),
            .clientCalls = CoreManager::GetControlService().Activity().GetVersion(),
            .historyDirty = history.IsDirty(),
            .playing = CoreManager::GetPlaySession().IsSaveBlocked(),
            .attached = RemoteSessionRegistry::GetInstance().GetRemote() != nullptr,
        };
        // A click, Enter or Tab is what ends an edit in a panel, whichever it is
        const bool input = ImGui::GetCurrentContext() != nullptr && (ImGui::IsMouseReleased(ImGuiMouseButton_Left) || ImGui::IsKeyPressed(ImGuiKey_Enter, false) ||
                                                                     ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false) || ImGui::IsKeyPressed(ImGuiKey_Tab, false));
        if (input || !_everRead || causes != _causes) {
            _causes = causes;
            _everRead = true;
            NoteCause();
        }
        if (_wait == 0 || --_wait != 0) {
            return;
        }
        Read();
        if (eastl::exchange(_again, false)) {
            NoteCause();
        }
    }

    bool SaveAllModel::RunCommand(StringView /*id*/, StringView /*argument*/) {
        // Any command may make or save an edit; another model or panel runs it
        NoteCause();
        return false;
    }

    void SaveAllModel::NoteCause() {
        if (_wait == 0) {
            _wait = kReadDelay;
        } else {
            _again = true;
        }
    }

    void SaveAllModel::Read() {
        EditorUnsavedDocuments unsaved = CoreManager::GetEditorDocuments().CollectUnsaved();
        const size_t count = unsaved.saveable.size();
        const bool allSaved = count == 0 && unsaved.blocked.empty() && unsaved.held.empty();
        const Vector<EditorDocumentState> leftScenes = TakeLeftScenes(unsaved.blocked);
        _view.canSave = count > 0;
        if (count > 1) {
            _view.label = "Save {}"_format(count);
        } else {
            _view.label = allSaved ? "Saved" : "Save";
        }

        String tooltip;
        if (allSaved) {
            tooltip = "All saved";
        } else if (count == 1) {
            tooltip = "Save {}"_format(FileName(unsaved.saveable.front()));
        } else if (count > 1) {
            AppendSection(tooltip, "Save {} files:"_format(count), unsaved.saveable);
        }
        if (!unsaved.blocked.empty()) {
            AppendSection(tooltip, "{}:"_format(BlockedReason()), unsaved.blocked);
        }
        AppendSection(tooltip, "{}:"_format(kOpenSceneReason), leftScenes, &SceneName);
        AppendSection(tooltip, "Not saved by this (two editors hold it, or it can only be discarded):", unsaved.held);
        _view.tooltip = eastl::move(tooltip);
    }

    void SaveAllDocuments(EditorDocuments& documents) {
        documents.SaveAll();
        WarnOfLostEdits(documents.GetLost());
        EditorUnsavedDocuments left = documents.CollectUnsaved();
        const size_t count = left.saveable.size() + left.blocked.size() + left.held.size();
        if (count == 0) {
            return;
        }
        const Vector<EditorDocumentState> leftScenes = TakeLeftScenes(left.blocked);
        String text = "Not saved: ";
        size_t listed = 0;
        // The left scenes first: the toast lists few, and these are the ones to open
        for (size_t i = 0; i < leftScenes.size() && listed < kMaxToastedFiles; ++i, ++listed) {
            AppendFormat(text, "{}scene {}", listed == 0 ? "" : ", ", leftScenes[i].name);
        }
        for (const Vector<EditorDocumentState>* files : {&left.saveable, &left.blocked, &left.held}) {
            for (size_t i = 0; i < files->size() && listed < kMaxToastedFiles; ++i, ++listed) {
                AppendFormat(text, "{}{}", listed == 0 ? "" : ", ", FileName((*files)[i]));
            }
        }
        if (listed < count) {
            AppendFormat(text, " and {} more", count - listed);
        }
        if (!left.blocked.empty()) {
            AppendFormat(text, ". {}", BlockedReason());
        }
        if (!leftScenes.empty()) {
            AppendFormat(text, ". {}", kOpenSceneReason);
        }
        LOG_WARNING("Save All: {}", text);
        EditorToastEvent::Emit(ToastLevel::Warning, text);
    }

}  // namespace BECore
