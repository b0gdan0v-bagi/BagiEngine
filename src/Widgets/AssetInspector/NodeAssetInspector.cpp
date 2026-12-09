#include "NodeAssetInspector.h"

#include <BECore/Scene/NodeFileDocument.h>
#include <BECore/Widgets/ContentDocuments.h>
#include <Widgets/AssetInspector/AssetInspectorText.h>
#include <Widgets/ConfigEditor/ConfigDocumentStore.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/EditorLayout/EditorControls.h>
#include <Widgets/Icons/IconsLucide.h>
#include <Widgets/ImGuiTheme.h>
#include <imgui.h>

namespace BECore {

    namespace {

        constexpr StringView kNoDocument = "Read only: the editor has no document for this file";

    }  // namespace

    NodeAssetInspector::NodeAssetInspector(const AssetInspectorContext& context) : _documents(context.documents), _path(context.path) {
        FindDocument();
    }

    NodeAssetInspector::~NodeAssetInspector() {
        // The undo target is given back by `~IUndoTarget`
        if (ConfigDocumentStore* const store = ConfigDocumentStoreRegistry::GetInstance().Get()) {
            store->ReleaseSave(*this);
        }
    }

    void NodeAssetInspector::FindDocument() {
        const std::expected<ContentDocument*, ControlError> opened = _documents.Open(_path.ToStringView());
        if (!opened) {
            _refusal = opened.error().message;
            return;
        }
        ContentDocument* const document = *opened;
        if (document == nullptr) {
            _refusal = kNoDocument;
            return;
        }
        const EditorDocumentState info = document->GetInfo();
        if (info.kind != EditorDocumentKind::NodeFile) {
            _refusal = kNoDocument;
            return;
        }
        _document = static_cast<NodeFileDocument*>(document);
        _name = info.id;
        _refusal.clear();
    }

    void NodeAssetInspector::OnFileChanged() {
        if (_document == nullptr) {
            FindDocument();
            return;
        }
        const uint64_t before = _document->GetRevision();
        const std::expected<void, ControlError> read = _document->Refresh();
        // A file that no longer loads leaves the last state read, under the reason
        _problem = read ? String() : read.error().message;
        _written = _written || _document->GetRevision() != before;
    }

    bool NodeAssetInspector::HasUnsavedEdits() const {
        return _document != nullptr && _document->HasUnsavedEdits();
    }

    void NodeAssetInspector::OnFocusGained() {
        // A window that takes no edit leaves the target, as every other window does
        if (_document != nullptr) {
            ClaimSave();
            EditorUndoRegistry::GetInstance().Focus(*this);
        }
    }

    void NodeAssetInspector::OnHidden() {
        GiveBackUndoTarget();
    }

    void NodeAssetInspector::ClaimSave() {
        // With no Config Editor panel nothing else answers `config.save`
        if (ConfigDocumentStore* const store = ConfigDocumentStoreRegistry::GetInstance().Get()) {
            store->ClaimSave(*this);
        }
    }

    void NodeAssetInspector::GiveBackUndoTarget() {
        EditorUndoRegistry::GetInstance().Release(*this);
        if (ConfigDocumentStore* const store = ConfigDocumentStoreRegistry::GetInstance().Get()) {
            store->ReleaseSave(*this);
        }
    }

    bool NodeAssetInspector::RunCommand(StringView id) {
        if (!EditorUndoRegistry::GetInstance().IsTarget(*this)) {
            return false;
        }
        const auto is = [id](PoolString command) { return id == command.ToStringView(); };
        if (is(EditorCommandIds::kEditUndo)) {
            Step(true);
        } else if (is(EditorCommandIds::kEditRedo)) {
            Step(false);
        } else if (is(EditorCommandIds::kConfigSave)) {
            Save();
        } else {
            return false;
        }
        return true;
    }

    void NodeAssetInspector::Step(bool undo) {
        const std::expected<EditResult, ControlError> done = undo ? _document->Undo() : _document->Redo();
        if (!done) {
            _line = done.error().message;
            _notes.clear();
            _lineRevision = _document->GetRevision();
        }
    }

    bool NodeAssetInspector::TakeFileWritten() {
        return eastl::exchange(_written, false);
    }

    const CommandHistory& NodeAssetInspector::GetHistory() const {
        return _document != nullptr ? _document->PeekHistory() : _noHistory;
    }

    EditResult NodeAssetInspector::JumpTo(size_t position) {
        if (_document == nullptr) {
            return EditResult::NothingToDo;
        }
        const std::expected<EditResult, ControlError> done = _document->JumpTo(position);
        return done ? *done : EditResult::NothingToDo;
    }

    void NodeAssetInspector::Save() {
        // The rule of the Save button: only edits are written
        if (_document == nullptr || !_document->HasUnsavedEdits()) {
            return;
        }
        std::expected<Vector<String>, ControlError> saved = _document->Save();
        _line.clear();
        _notes.clear();
        if (saved) {
            _notes = std::move(*saved);
            _written = true;
        } else {
            _line = saved.error().message;
        }
        _lineRevision = _document->GetRevision();
    }

    bool NodeAssetInspector::DrawToolbar() {
        const bool unsaved = _document->HasUnsavedEdits();
        ImGui::BeginDisabled(!unsaved);
        const bool save = IconTextButton(ICON_LC_SAVE, "Save", "Write the unsaved changes to the node file");
        ImGui::EndDisabled();
        if (unsaved) {
            ImGui::SameLine();
            ImGui::TextColored(GetImGuiPalette().warning, "(unsaved changes)");
        }
        // A line belongs to the state of the document it was said for
        if (_lineRevision != _document->GetRevision()) {
            _line.clear();
            _notes.clear();
        }
        if (!_problem.empty()) {
            DrawAssetWarning(_problem);
        }
        if (!_line.empty()) {
            DrawAssetWarning(_line);
        }
        for (const String& note : _notes) {
            DrawAssetLine(ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled), note);
        }
        ImGui::Separator();
        return save;
    }

    void NodeAssetInspector::Draw() {
        if (_document == nullptr) {
            GiveBackUndoTarget();
            DrawAssetWarning(_refusal);
            return;
        }
        // Every frame: a store that is new since the window opened has to hear of it
        if (EditorUndoRegistry::GetInstance().IsTarget(*this)) {
            ClaimSave();
        }
        ImGui::PushID("nodeAsset");
        const bool save = DrawToolbar();
        ImGui::PopID();
        // After the walk of the body: a gesture that ends in the frame of the click is written first
        if (save) {
            Save();
        }
    }

}  // namespace BECore
