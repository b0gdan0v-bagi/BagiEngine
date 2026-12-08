#include "PrefabOverridesInspector.h"

#include <BECore/Reflection/ClassMeta.h>
#include <BECore/Reflection/TypeRegistry.h>
#include <BECore/Scene/IComponent.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneNode.h>
#include <EASTL/algorithm.h>
#include <Widgets/EditorLayout/EditorControls.h>
#include <Widgets/Feedback/TouchHighlights.h>
#include <Widgets/Icons/IconsLucide.h>
#include <imgui.h>

namespace BECore {

    namespace {

        constexpr size_t kButtonIdSize = 32;
        constexpr const char* kRevertAllTooltip = "Revert every override of this node and below; the name of this node stays";

        /// Whether @p item is about @p component: its node, its class and its place among those of the class
        bool IsAbout(const InstanceOverride& item, const IComponent& component) {
            const SceneNode* const node = component.TryGetNode();
            const StringView type = component.GetTypeMeta().typeName;
            if (node == nullptr || item.node != node->GetRuntimeId() || item.componentType != type) {
                return false;
            }
            uint32_t ordinal = 0;
            for (const IntrusivePtr<IComponent>& earlier : node->GetComponents()) {
                if (earlier.Get() == &component) {
                    break;
                }
                ordinal += earlier->GetTypeMeta().typeName == type ? 1u : 0u;
            }
            return item.componentOrdinal == ordinal;
        }

        bool IsFieldRevert(InstanceOverrideKind kind) {
            return kind == InstanceOverrideKind::NodeField || kind == InstanceOverrideKind::ComponentField || kind == InstanceOverrideKind::ElementField;
        }

    }  // namespace

    PrefabOverridesInspector::PrefabOverridesInspector(NodeFileImages& images) : _overrides(images) {}

    void PrefabOverridesInspector::Inspect(SceneNode& node) {
        _requested.reset();
        _allRequested = false;
        _items = {};
        _node = node.GetRuntimeId();
        _place = _overrides.PlaceOf(node);
        if (_place == InstancePlaceKind::Outside || _place == InstancePlaceKind::Generated) {
            return;
        }
        _ref = _overrides.FindBase(node)->GetSourceRef();
        _items = _overrides.Of(node);
        if (_version != _overrides.GetListVersion()) {
            _version = _overrides.GetListVersion();
            ComposeRows();
        }
    }

    void PrefabOverridesInspector::ComposeRows() {
        _rows.resize(_items.size());
        _canRevertAll = false;
        for (size_t i = 0; i < _items.size(); ++i) {
            const InstanceOverride& item = _items[i];
            Row& row = _rows[i];
            row.value.clear();
            pugi::xml_document saved;
            if (item.field != nullptr && saved.load_buffer(item.prefab.data(), item.prefab.size())) {
                row.value = DescribeSavedValue(*item.field->type, item.field->name, saved.document_element());
            }
            if (!item.IsRevertible()) {
                row.tooltip = "Cannot be reverted: {}"_format(item.refusal);
                continue;
            }
            row.tooltip = item.field != nullptr ? "Revert to the prefab: {}"_format(row.value) : String("Revert to the prefab");
            const bool ownName = item.kind == InstanceOverrideKind::NodeField && item.node == _node && item.field->name == "name";
            _canRevertAll = _canRevertAll || !ownName;
        }
    }

    bool PrefabOverridesInspector::IsOfPrefab(const IComponent& component) const {
        const SceneNode* const node = component.TryGetNode();
        return _place == InstancePlaceKind::Paired && node != nullptr && node->GetRuntimeId() == _node &&
               eastl::none_of(_items.begin(), _items.end(), [&component](const InstanceOverride& item) { return item.kind == InstanceOverrideKind::ComponentAdded && IsAbout(item, component); });
    }

    void PrefabOverridesInspector::DrawSection() {
        if (_place == InstancePlaceKind::Outside || _place == InstancePlaceKind::Generated) {
            return;
        }
        if (!ImGui::CollapsingHeader(ICON_LC_PACKAGE " Prefab overrides##prefab_overrides", ImGuiTreeNodeFlags_DefaultOpen)) {
            return;
        }
        ImGui::Indent();
        ImGui::TextDisabled("Node file: %s", _ref.CStr());
        if (_place == InstancePlaceKind::Unreadable) {
            ImGui::TextDisabled("The node file does not load, the log says why");
        } else if (_items.empty()) {
            ImGui::TextDisabled("No overrides");
        } else {
            for (size_t i = 0; i < _items.size(); ++i) {
                char id[kButtonIdSize];
                snprintf(id, sizeof(id), "revert_override%zu", i);
                ImGui::BeginDisabled(!_items[i].IsRevertible());
                if (IconButton(ICON_LC_UNDO_2, _rows[i].tooltip.c_str(), id)) {
                    _requested = i;
                }
                ImGui::EndDisabled();
                ImGui::SameLine();
                ImGui::PushTextWrapPos(0.0f);
                ImGui::TextUnformatted(_items[i].label.c_str());
                ImGui::PopTextWrapPos();
            }
            ImGui::BeginDisabled(!_canRevertAll);
            if (IconTextButton(ICON_LC_UNDO_2, "Revert all##revert_all_overrides", kRevertAllTooltip)) {
                _allRequested = true;
            }
            ImGui::EndDisabled();
        }
        ImGui::Unindent();
        ImGui::Spacing();
    }

    bool PrefabOverridesInspector::RequestChangesTree() const {
        return _allRequested || (_requested && !IsFieldRevert(_items[*_requested].kind));
    }

    void PrefabOverridesInspector::Apply(Scene& scene, SceneNode& node) {
        if (_allRequested) {
            _overrides.RevertAll(scene, node);
        } else if (_requested) {
            const InstanceOverride& item = _items[*_requested];
            // The value is the person's choice now, as after an edit of the field
            if (item.kind == InstanceOverrideKind::ComponentField) {
                TouchHighlights::GetInstance().Dismiss(item.node, item.componentType, item.field->name);
            }
            _overrides.Revert(scene, item);
        }
        _requested.reset();
        _allRequested = false;
        _items = {};
    }

    Span<const ComponentFieldDifference> PrefabOverridesInspector::Compare(IComponent& component) {
        _differences.clear();
        for (size_t i = 0; i < _items.size(); ++i) {
            const InstanceOverride& item = _items[i];
            // A hidden field is drawn by no inspector; its row of the section is the way back
            if (item.kind == InstanceOverrideKind::ComponentField && !item.field->attributes.hidden && IsAbout(item, component)) {
                const StringView value(_rows[i].value.data(), _rows[i].value.size());
                _differences.push_back({item.field->name, value, !item.field->attributes.readOnly, ComponentBaselineKind::Prefab});
            }
        }
        return {_differences.data(), _differences.size()};
    }

    Optional<size_t> PrefabOverridesInspector::FindFieldItem(const IComponent& component, StringView field) const {
        for (size_t i = 0; i < _items.size(); ++i) {
            const InstanceOverride& item = _items[i];
            if (item.kind == InstanceOverrideKind::ComponentField && item.field->name == field && IsAbout(item, component)) {
                return i;
            }
        }
        return {};
    }

    bool PrefabOverridesInspector::Reset(IComponent& component, StringView field) {
        const Optional<size_t> item = FindFieldItem(component, field);
        if (!item || !_items[*item].IsRevertible() || _items[*item].field->attributes.readOnly) {
            return false;
        }
        _requested = item;
        return true;
    }

}  // namespace BECore
