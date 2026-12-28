#include "NodeAssetInspector.h"

#include <BECore/Scene/IComponent.h>
#include <BECore/Scene/NodeFileDocument.h>
#include <BECore/Scene/SceneNode.h>
#include <EASTL/algorithm.h>
#include <Widgets/AssetInspector/NodeFileEdits.h>
#include <Widgets/SceneEditor/ComponentInspectors.h>
#include <Widgets/SceneEditor/ComponentListView.h>
#include <imgui.h>
#include <imgui_internal.h>

namespace BECore {

    namespace {

        /// A body is at least this tall, in the font size, so a window whose common part is long still shows a tree
        constexpr float kBodyMinHeightEm = 20.0f;
        // Narrower than the tree's column and this beside it, the node stands under the tree
        constexpr float kNodeBesideMinWidthEm = 16.0f;
        constexpr float kStackedTreeHeightEm = 14.0f;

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

    NodeAssetInspector::NodeAssetInspector(const AssetInspectorContext& context) : XmlDocumentAssetInspector(context, EditorDocumentKind::NodeFile) {}

    NodeFileDocument* NodeAssetInspector::GetDocument() const {
        return static_cast<NodeFileDocument*>(GetFile());
    }

    void NodeAssetInspector::Draw() {
        if (!BeginDocument()) {
            return;
        }
        if (_view.Sync(*GetDocument())) {
            // The pointers of the panel's state and of an edit in flight were into the old trees
            _hierarchy.Reset();
            _editing = false;
        }
        _tree.Update();
        _heldBeforeWidgets = ImGui::GetActiveID();
        _textHeld = false;
        ImGui::PushID("nodeAsset");
        const bool save = DrawToolbar("Write the unsaved changes to the node file");
        DrawBody();
        ImGui::PopID();
        // After the walk of the body: a gesture that ends in the frame of the click is written first
        FinishGesture();
        if (save) {
            Save();
        }
    }

    void NodeAssetInspector::OnHidden() {
        if (_editing) {
            // Another writer wins here as it does while the window shows
            if (_view.Sync(*GetDocument())) {
                _hierarchy.Reset();
                _editing = false;
            } else if (IsHeldByMouse(_editingItem)) {
                _editing = false;
                _view.Invalidate();
            } else {
                WriteEdit();
            }
        }
        XmlDocumentAssetInspector::OnHidden();
    }

    void NodeAssetInspector::DrawBody() {
        if (_view.GetRoot() == nullptr) {
            return;
        }
        const float em = ImGui::GetFontSize();
        const float height = eastl::max(ImGui::GetContentRegionAvail().y, em * kBodyMinHeightEm);
        const bool stacked = ImGui::GetContentRegionAvail().x < em * (HierarchyPanel::kColumnWidthInEm + kNodeBesideMinWidthEm);
        const ImVec2 tree = stacked ? ImVec2(0.0f, em * kStackedTreeHeightEm) : ImVec2(em * HierarchyPanel::kColumnWidthInEm, height);
        ImGui::BeginChild("##tree", tree, ImGuiChildFlags_Borders | ImGuiChildFlags_AlwaysUseWindowPadding);
        HierarchyPanel::Draw(_tree, _hierarchy);
        ImGui::EndChild();
        if (!stacked) {
            ImGui::SameLine();
        }
        ImGui::BeginChild("##node", ImVec2(0.0f, height), ImGuiChildFlags_Borders | ImGuiChildFlags_AlwaysUseWindowPadding);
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
        ImGui::BeginDisabled(!TakesSteps());
        if (ImGui::InputInt("Layer", &layer)) {
            node->SetLayer(layer);
            changed = true;
        }
        ImGui::EndDisabled();
        ImGui::Separator();
        NodeComponentList list(*node, _labels, !TakesSteps(), changed);
        // Nothing is removable, so no removal is asked for
        static_cast<void>(DrawComponentList(list));
        if (changed) {
            _editing = true;
            _editingItem = FindChangeOwner(_heldBeforeWidgets);
            SetEditLine({});
        }
        // A number's typing is kept by its field's id through new trees, while a committed text field drops it. ImGui's flag tells a number's input
        const ImGuiContext& context = *ImGui::GetCurrentContext();
        const bool number = context.InputTextState.ID == context.ActiveId && (context.InputTextState.Flags & ImGuiInputTextFlags_LocalizeDecimalPoint) != 0;
        _textHeld = !number && context.PlatformImeData.WantTextInput && ImGui::IsWindowFocused(ImGuiFocusedFlags_ChildWindows);
    }

    void NodeAssetInspector::FinishGesture() {
        if (_editing) {
            // A write makes the trees anew, and a text field taken up over the old ones loses what is typed and the keyboard: it is waited for
            if (_textHeld || (_editingItem != 0 && ImGui::GetActiveID() == _editingItem)) {
                return;
            }
            if (!WriteEdit()) {
                return;
            }
        }
        // The edit is written, so the selection may move
        if (SceneNode* const clicked = _tree.TakeClicked()) {
            _view.Select(clicked);
        }
    }

    bool NodeAssetInspector::WriteEdit() {
        _editing = false;
        const std::expected<void, String> applied = NodeFileEdits::Apply(*GetDocument(), _view);
        if (!applied) {
            // What the document does not hold goes off the screen: the trees are made again from it
            SetEditLine(applied.error());
            _view.Invalidate();
        }
        return applied.has_value();
    }

}  // namespace BECore
