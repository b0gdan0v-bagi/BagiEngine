#include "NodeAssetInspector.h"

#include <BECore/Scene/IComponent.h>
#include <BECore/Scene/NodeFileDocument.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Widgets/ContentDocuments.h>
#include <EASTL/algorithm.h>
#include <Widgets/AssetInspector/AssetInspectorText.h>
#include <Widgets/AssetInspector/NodeFileEdits.h>
#include <Widgets/ConfigEditor/ConfigDocumentStore.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/EditorLayout/EditorControls.h>
#include <Widgets/Icons/IconsLucide.h>
#include <Widgets/ImGuiTheme.h>
#include <Widgets/SceneEditor/ComponentInspectors.h>
#include <Widgets/SceneEditor/ComponentListView.h>
#include <imgui.h>

namespace BECore {

    namespace {

        constexpr StringView kNoDocument = "Read only: the editor has no document for this file";
        /// A body is at least this tall, in the font size, so a window whose common part is long still shows a tree
        constexpr float kBodyMinHeightEm = 20.0f;

        /// The components of a node, as headers whose body is the Scene Editor's inspector of the component: over a node that no scene holds, so no touches,
        /// no baseline and nothing to remove. @p changed is set by the first edit
        class NodeComponentList final : public IComponentListSource {
        public:
            NodeComponentList(const SceneNode& node, const Vector<String>& labels, bool readOnly, bool& changed) : _node(node), _labels(labels), _readOnly(readOnly), _changed(changed) {}

            [[nodiscard]] size_t GetCount() const override {
                return _node.GetComponents().size();
            }

            [[nodiscard]] const char* GetTypeName(size_t index) const override {
                return _labels[index].c_str();
            }

            [[nodiscard]] bool IsReadOnly() const override {
                return _readOnly;
            }

            [[nodiscard]] bool IsRemovable() const override {
                return false;
            }

            void DrawFields(size_t index) override {
                IComponent& component = *_node.GetComponents()[index];
                if (component.CanBeDisabled()) {
                    bool enabled = component.IsEnabled();
                    if (ImGui::Checkbox("Enabled", &enabled)) {
                        component.SetEnabled(enabled);
                        _changed = true;
                    }
                }
                if (RenderComponentInspector(&component)) {
                    _changed = true;
                }
            }

        private:
            const SceneNode& _node;
            const Vector<String>& _labels;
            bool _readOnly;
            bool& _changed;
        };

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
        if (!_editLine.empty()) {
            DrawAssetWarning(_editLine);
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
        if (_view.Sync(*_document)) {
            // The pointers of the panel's state and of an edit in flight were into the old trees
            _hierarchy.Reset();
            _editing = false;
        }
        _tree.Update();
        ImGui::PushID("nodeAsset");
        const bool save = DrawToolbar();
        DrawBody();
        ImGui::PopID();
        // After the walk of the body: a gesture that ends in the frame of the click is written first
        FinishGesture();
        if (save) {
            Save();
        }
    }

    void NodeAssetInspector::DrawBody() {
        if (_view.GetRoot() == nullptr) {
            return;
        }
        const float em = ImGui::GetFontSize();
        const float height = eastl::max(ImGui::GetContentRegionAvail().y, em * kBodyMinHeightEm);
        ImGui::BeginChild("##tree", ImVec2(em * HierarchyPanel::kColumnWidthInEm, height), true);
        HierarchyPanel::Draw(_tree, _hierarchy);
        ImGui::EndChild();
        ImGui::SameLine();
        ImGui::BeginChild("##node", ImVec2(0.0f, height), true);
        DrawNode();
        ImGui::EndChild();
    }

    void NodeAssetInspector::UpdateLabels() {
        const SceneNode* const node = _view.GetSelected();
        if (_labelsNode == node && _labelsGeneration == _view.GetGeneration()) {
            return;
        }
        _labelsNode = node;
        _labelsGeneration = _view.GetGeneration();
        _labels.clear();
        for (const IntrusivePtr<IComponent>& component : node->GetComponents()) {
            const StringView type = component->GetTypeMeta().typeName;
            _labels.emplace_back(type.data(), type.size());
        }
    }

    void NodeAssetInspector::DrawNode() {
        SceneNode* const node = _view.GetSelected();
        if (node == nullptr) {
            return;
        }
        UpdateLabels();
        ImGui::TextDisabled("Name");
        ImGui::SameLine();
        ImGui::TextUnformatted(node->GetName().CStr());
        if (NodeFileView::IsInstance(*node)) {
            const SceneNode* origin = node;
            while (origin->GetSourceRef().Empty() && origin->GetParent() != nullptr) {
                origin = origin->GetParent();
            }
            ImGui::TextDisabled("%s", origin == node ? "From the node file" : "Inside an instance of the node file");
            ImGui::SameLine();
            ImGui::TextUnformatted(origin->GetSourceRef().CStr());
            ImGui::PushTextWrapPos(0.0f);
            ImGui::TextDisabled("A change here is an override that this file keeps in the node that names that file");
            ImGui::PopTextWrapPos();
        }
        bool changed = false;
        int32_t layer = node->GetLayer();
        if (ImGui::InputInt("Layer", &layer)) {
            node->SetLayer(layer);
            changed = true;
        }
        ImGui::Separator();
        NodeComponentList list(*node, _labels, !TakesSteps(), changed);
        // Nothing is removable, so no removal is asked for
        static_cast<void>(DrawComponentList(list));
        if (changed) {
            _editing = true;
            _editLine.clear();
        }
    }

    void NodeAssetInspector::FinishGesture() {
        if (ImGui::IsAnyItemActive()) {
            return;
        }
        if (_editing) {
            _editing = false;
            if (const std::expected<void, String> applied = NodeFileEdits::Apply(*_document, _view); !applied) {
                // What the document does not hold goes off the screen: the trees are made again from it
                _editLine = applied.error();
                _view.Invalidate();
                return;
            }
        }
        // The edit is written, so the selection may move
        if (SceneNode* const clicked = _tree.TakeClicked()) {
            _view.Select(clicked);
        }
    }

}  // namespace BECore
