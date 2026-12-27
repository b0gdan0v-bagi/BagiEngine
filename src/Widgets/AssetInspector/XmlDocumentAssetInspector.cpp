#include "XmlDocumentAssetInspector.h"

#include <BECore/Widgets/ContentDocuments.h>
#include <BECore/Widgets/XmlFileDocument.h>
#include <Widgets/AssetInspector/AssetInspectorText.h>
#include <Widgets/ConfigEditor/ConfigDocumentStore.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/EditorLayout/EditorControls.h>
#include <Widgets/Icons/IconsLucide.h>
#include <Widgets/ImGuiTheme.h>
#include <imgui.h>
#include <imgui_internal.h>

namespace BECore {

    namespace {

        constexpr StringView kNoDocument = "Read only: the editor has no document for this file";

    }  // namespace

    XmlDocumentAssetInspector::XmlDocumentAssetInspector(const AssetInspectorContext& context, EditorDocumentKind kind) : _documents(context.documents), _path(context.path), _kind(kind) {
        FindDocument();
    }

    XmlDocumentAssetInspector::~XmlDocumentAssetInspector() {
        // The undo target is given back by `~IUndoTarget`
        if (ConfigDocumentStore* const store = ConfigDocumentStoreRegistry::GetInstance().Get()) {
            store->ReleaseSave(*this);
        }
    }

    void XmlDocumentAssetInspector::FindDocument() {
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
        if (info.kind != _kind) {
            _refusal = kNoDocument;
            return;
        }
        // The documents of the kinds these windows are made for are all of this type
        _file = static_cast<XmlFileDocument*>(document);
        _name = info.id;
        _refusal.clear();
    }

    void XmlDocumentAssetInspector::OnFileChanged() {
        if (_file == nullptr) {
            FindDocument();
            return;
        }
        const uint64_t before = _file->GetRevision();
        const std::expected<void, ControlError> read = _file->Refresh();
        // A file that no longer loads leaves the last state read, under the reason
        _problem = read ? String() : read.error().message;
        _written = _written || _file->GetRevision() != before;
    }

    bool XmlDocumentAssetInspector::HasUnsavedEdits() const {
        return _file != nullptr && _file->HasUnsavedEdits();
    }

    void XmlDocumentAssetInspector::OnFocusGained() {
        // A window that takes no edit leaves the target, as every other window does
        if (_file != nullptr) {
            ClaimSave();
            EditorUndoRegistry::GetInstance().Focus(*this);
        }
    }

    void XmlDocumentAssetInspector::OnHidden() {
        GiveBackUndoTarget();
    }

    void XmlDocumentAssetInspector::ClaimSave() {
        // With no config editor widget nothing else answers `config.save`
        if (ConfigDocumentStore* const store = ConfigDocumentStoreRegistry::GetInstance().Get()) {
            store->ClaimSave(*this);
        }
    }

    void XmlDocumentAssetInspector::GiveBackUndoTarget() {
        EditorUndoRegistry::GetInstance().Release(*this);
        if (ConfigDocumentStore* const store = ConfigDocumentStoreRegistry::GetInstance().Get()) {
            store->ReleaseSave(*this);
        }
    }

    bool XmlDocumentAssetInspector::RunCommand(StringView id) {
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

    void XmlDocumentAssetInspector::Step(bool undo) {
        const std::expected<EditResult, ControlError> done = undo ? _file->Undo() : _file->Redo();
        if (!done) {
            _line = done.error().message;
            _notes.clear();
            _lineRevision = _file->GetRevision();
        }
    }

    bool XmlDocumentAssetInspector::TakeFileWritten() {
        return eastl::exchange(_written, false);
    }

    const CommandHistory& XmlDocumentAssetInspector::GetHistory() const {
        return _file != nullptr ? _file->PeekHistory() : _noHistory;
    }

    EditResult XmlDocumentAssetInspector::JumpTo(size_t position) {
        if (_file == nullptr) {
            return EditResult::NothingToDo;
        }
        const std::expected<EditResult, ControlError> done = _file->JumpTo(position);
        return done ? *done : EditResult::NothingToDo;
    }

    void XmlDocumentAssetInspector::Save() {
        // The rule of the Save button: only edits are written
        if (_file == nullptr || !_file->HasUnsavedEdits()) {
            return;
        }
        std::expected<Vector<String>, ControlError> saved = _file->Save();
        _line.clear();
        _notes.clear();
        if (saved) {
            _notes = std::move(*saved);
            _written = true;
        } else {
            _line = saved.error().message;
        }
        _lineRevision = _file->GetRevision();
    }

    uint32_t XmlDocumentAssetInspector::FindChangeOwner(uint32_t heldBefore) {
        const ImGuiContext& context = *ImGui::GetCurrentContext();
        if (context.ActiveId != 0 && context.ActiveIdHasBeenEditedBefore) {
            return context.ActiveId;
        }
        // In a press frame what was held ahead of the widgets can be the tab or button just pressed, with a value a field gives as it is left
        return ImGui::IsMouseClicked(ImGuiMouseButton_Left) ? 0 : heldBefore;
    }

    bool XmlDocumentAssetInspector::IsHeldByMouse(uint32_t item) {
        return item != 0 && ImGui::GetActiveID() == item && ImGui::IsMouseDown(ImGuiMouseButton_Left);
    }

    bool XmlDocumentAssetInspector::BeginDocument() {
        if (_file == nullptr) {
            _drewRefusal = true;
            GiveBackUndoTarget();
            DrawAssetWarning(_refusal);
            return false;
        }
        // The focus may have arrived while there was no document to claim for, and it does not arrive again
        if (eastl::exchange(_drewRefusal, false) && ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows)) {
            OnFocusGained();
        }
        // Every frame: a store that is new since the window opened has to hear of it
        if (EditorUndoRegistry::GetInstance().IsTarget(*this)) {
            ClaimSave();
        }
        return true;
    }

    bool XmlDocumentAssetInspector::DrawToolbar(const char* saveTooltip) {
        const bool unsaved = _file->HasUnsavedEdits();
        ImGui::BeginDisabled(!unsaved);
        const bool save = IconTextButton(ICON_LC_SAVE, "Save", saveTooltip);
        ImGui::EndDisabled();
        if (unsaved) {
            ImGui::SameLine();
            ImGui::TextColored(GetImGuiPalette().warning, "(unsaved changes)");
        }
        // A line belongs to the state of the document it was said for
        if (_lineRevision != _file->GetRevision()) {
            _line.clear();
            _notes.clear();
        }
        if (!_problem.empty()) {
            DrawAssetWarning(_problem);
        }
        if (!_line.empty()) {
            DrawAssetWarning(_line);
        }
        if (!_editLine.empty()) {
            DrawAssetWarning(_editLine);
        }
        for (const String& note : _notes) {
            DrawAssetLine(ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled), note);
        }
        ImGui::Separator();
        return save;
    }

}  // namespace BECore
