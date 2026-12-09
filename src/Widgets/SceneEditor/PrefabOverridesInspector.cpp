#include "PrefabOverridesInspector.h"

#include <BECore/Edit/EditJournal.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/Edit/SceneSnapshot.h>
#include <BECore/GameManager/CoreManager.h>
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
        constexpr const char* kApplyAllTooltip = "Write the fields of this node and below that were edited here into the node file, so every instance follows. A value the code wrote is left out";
        constexpr const char* kByCodeTooltip = "Written by code, not edited: only what was edited here is applied";
        constexpr const char* kNoUndoTooltip = "Nothing to take back: an apply to a prefab made in this editor can be taken back here";
        constexpr size_t kToastLines = 2;
        constexpr size_t kUndoLimit = 8;
        constexpr StringView kNameField = "name";

        /// What an apply of @p kind does to the node file, as the start of a sentence
        const char* ApplyVerb(InstanceOverrideKind kind) {
            switch (kind) {
                case InstanceOverrideKind::ComponentAdded:
                    return "Insert the component into";
                case InstanceOverrideKind::ComponentRemoved:
                    return "Remove the component from";
                case InstanceOverrideKind::WholeComponent:
                    return "Write the whole component into";
                case InstanceOverrideKind::ChildAdded:
                    return "Insert the child node into";
                case InstanceOverrideKind::ChildRemoved:
                    return "Remove the child node from";
                case InstanceOverrideKind::ElementAdded:
                    return "Insert the canvas element into";
                case InstanceOverrideKind::ElementRemoved:
                    return "Remove the canvas element from";
                case InstanceOverrideKind::PartAdded:
                    return "Insert the UI component into";
                case InstanceOverrideKind::PartRemoved:
                    return "Remove the UI component from";
                default:
                    return "Write the edited value into";
            }
        }

        String JoinFiles(const Vector<String>& files) {
            String joined;
            for (const String& file : files) {
                joined += joined.empty() ? "" : ", ";
                joined += file;
            }
            return joined;
        }

        /// Whether @p item is about @p component: its node, its class and its place among those of the class
        bool IsAbout(const InstanceOverride& item, const IComponent& component) {
            const SceneNode* const node = component.TryGetNode();
            const StringView type = component.GetTypeMeta().typeName;
            if (node == nullptr || item.node != node->GetRuntimeId() || item.componentType != type) {
                return false;
            }
            return item.componentOrdinal == ComponentOrdinalOf(*node, component);
        }

    }  // namespace

    PrefabOverridesInspector::PrefabOverridesInspector(NodeFileImages& images, ContentDocuments& documents, NodeFileSync& sync) : _overrides(images), _documents(documents), _sync(sync) {
        ComposeUndoTooltip();
    }

    void PrefabOverridesInspector::Inspect(SceneNode& node) {
        _undoRequested = false;
        if (Scene* const scene = node.TryGetScene()) {
            const uint64_t root = scene->GetRootNode().GetRuntimeId();
            const size_t before = _undos.size();
            _undos.erase(eastl::remove_if(_undos.begin(), _undos.end(), [root](const PrefabApplyUndo& record) { return record.GetScene() != root; }), _undos.end());
            if (_undos.size() != before) {
                ComposeUndoTooltip();
            }
        }
        _requested.reset();
        _allRequested = false;
        _applyRequested.reset();
        _applyAllRequested = false;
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
        FollowJournal();
    }

    void PrefabOverridesInspector::FollowJournal() {
        const EditJournal& journal = CoreManager::GetSceneEditHistory().GetJournal();
        if (_editedList == _version && _editedJournal == journal.GetVersion() && _edited.size() == _items.size()) {
            return;
        }
        _editedList = _version;
        _editedJournal = journal.GetVersion();
        _edited.resize(_items.size());
        _canApplyAll = false;
        for (size_t i = 0; i < _items.size(); ++i) {
            _edited[i] = _rows[i].canApply && InstanceOverrides::IsEdited(_items[i], journal) ? 1 : 0;
            _canApplyAll = _canApplyAll || _edited[i] != 0;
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
            const bool isName = item.kind == InstanceOverrideKind::NodeField && item.field->name == kNameField;
            const char* const applyRefusal = item.ApplyRefusal();
            row.canApply = applyRefusal == nullptr && !isName;
            if (isName) {
                row.applyTooltip = "The name of an instance stays its own";
            } else if (applyRefusal != nullptr) {
                row.applyTooltip = "Cannot be applied: {}"_format(applyRefusal);
            } else {
                row.applyTooltip = "{} {}, so every instance follows"_format(ApplyVerb(item.kind), _ref.CStr());
            }
            if (!item.IsRevertible()) {
                row.tooltip = "Cannot be reverted: {}"_format(item.refusal);
                continue;
            }
            row.tooltip = item.field != nullptr ? "Revert to the prefab: {}"_format(row.value) : String("Revert to the prefab");
            const bool ownName = isName && item.node == _node;
            _canRevertAll = _canRevertAll || !ownName;
        }
    }

    bool PrefabOverridesInspector::IsOfPrefab(const IComponent& component) const {
        const SceneNode* const node = component.TryGetNode();
        return _place == InstancePlaceKind::Paired && node != nullptr && node->GetRuntimeId() == _node &&
               eastl::none_of(_items.begin(), _items.end(), [&component](const InstanceOverride& item) { return item.kind == InstanceOverrideKind::ComponentAdded && IsAbout(item, component); });
    }

    void PrefabOverridesInspector::ComposeUndoTooltip() {
        if (_undos.empty()) {
            _undoTooltip = kNoUndoTooltip;
            return;
        }
        const PrefabApplyUndo& last = _undos.back();
        _undoTooltip = "Take back the last apply: {} written into {}"_format(last.GetItemCount(), JoinFiles(last.GetFiles()));
    }

    void PrefabOverridesInspector::DrawUndoButton() {
        ImGui::BeginDisabled(_undos.empty());
        if (IconTextButton(ICON_LC_HISTORY, "Undo last apply##undo_apply_override", _undoTooltip.c_str())) {
            _undoRequested = true;
        }
        ImGui::EndDisabled();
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
                snprintf(id, sizeof(id), "apply_override%zu", i);
                const bool edited = i < _edited.size() && _edited[i] != 0;
                ImGui::BeginDisabled(!edited);
                if (IconButton(ICON_LC_UPLOAD, edited || !_rows[i].canApply ? _rows[i].applyTooltip.c_str() : kByCodeTooltip, id)) {
                    _applyRequested = PrefabApplyRequest::OfItem(_items[i]);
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
            ImGui::SameLine();
            ImGui::BeginDisabled(!_canApplyAll);
            if (IconTextButton(ICON_LC_UPLOAD, "Apply all##apply_all_overrides", kApplyAllTooltip)) {
                _applyAllRequested = true;
            }
            ImGui::EndDisabled();
            ImGui::SameLine();
        }
        if (_place != InstancePlaceKind::Unreadable) {
            DrawUndoButton();
        }
        ImGui::Unindent();
        ImGui::Spacing();
    }

    bool PrefabOverridesInspector::RequestChangesTree() const {
        return _allRequested || _applyRequested.has_value() || _applyAllRequested || _undoRequested || (_requested && !IsFieldKind(_items[*_requested].kind));
    }

    bool PrefabOverridesInspector::OffersApply(const IComponent& component) const {
        const SceneNode* const node = component.TryGetNode();
        return _place == InstancePlaceKind::Paired && node != nullptr && node->GetRuntimeId() == _node;
    }

    bool PrefabOverridesInspector::CanApplyComponent(const IComponent& component) const {
        for (size_t i = 0; i < _items.size() && i < _edited.size(); ++i) {
            if (_edited[i] != 0 && IsAbout(_items[i], component)) {
                return true;
            }
        }
        return false;
    }

    void PrefabOverridesInspector::RequestApplyComponent(const IComponent& component) {
        if (const SceneNode* const node = component.TryGetNode()) {
            _applyRequested = PrefabApplyRequest::OfComponent(*node, component);
        }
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
        } else if (_applyAllRequested || _applyRequested) {
            const PrefabApplyRequest request = _applyAllRequested ? PrefabApplyRequest::OfNode(node) : *_applyRequested;
            PrefabApplyResult result = _overrides.ApplyToPrefab(scene, request, CoreManager::GetSceneEditHistory().GetJournal(), _documents, _sync);
            if (!result.undo.Empty()) {
                if (_undos.size() == kUndoLimit) {
                    _undos.erase(_undos.begin());
                }
                _undos.push_back(eastl::move(result.undo));
                ComposeUndoTooltip();
            }
            _report = DescribeApply(result);
        } else if (_undoRequested) {
            UndoLast(scene);
        }
        _requested.reset();
        _allRequested = false;
        _applyRequested.reset();
        _applyAllRequested = false;
        _undoRequested = false;
        _items = {};
    }

    void PrefabOverridesInspector::UndoLast(Scene& scene) {
        if (_undos.empty()) {
            return;
        }
        _report = DescribeUndo(InstanceOverrides::UndoApplyToPrefab(scene, _undos.back(), CoreManager::GetSceneEditHistory().GetJournal(), _documents, _sync));
        // A record that was used is empty, one that was refused no longer holds: neither can be tried again
        _undos.pop_back();
        ComposeUndoTooltip();
    }

    Optional<PrefabApplyToast> PrefabOverridesInspector::TakeApplyReport() {
        Optional<PrefabApplyToast> report = eastl::move(_report);
        _report.reset();
        return report;
    }

    PrefabApplyToast PrefabOverridesInspector::DescribeApply(const PrefabApplyResult& result) {
        PrefabApplyToast toast;
        if (result.applied > 0) {
            toast.text = "Applied {} to {}"_format(result.applied, JoinFiles(result.files));
            toast.level = result.skipped.empty() && result.error.empty() ? ToastLevel::Success : ToastLevel::Warning;
        } else {
            toast.text = "Nothing was applied";
            toast.level = result.error.empty() ? ToastLevel::Info : ToastLevel::Error;
        }
        if (!result.error.empty()) {
            toast.text += ": {}"_format(result.error);
        }
        if (!result.skipped.empty()) {
            toast.text += ". Skipped {}: "_format(result.skipped.size());
            for (size_t i = 0; i < result.skipped.size() && i < kToastLines; ++i) {
                toast.text += i == 0 ? "" : "; ";
                toast.text += result.skipped[i];
            }
            if (result.skipped.size() > kToastLines) {
                toast.text += "; and {} more"_format(result.skipped.size() - kToastLines);
            }
        }
        for (const String& note : result.notes) {
            toast.text += ". {}"_format(note);
        }
        return toast;
    }

    PrefabApplyToast PrefabOverridesInspector::DescribeUndo(const PrefabUndoResult& result) {
        PrefabApplyToast toast;
        if (!result.error.empty()) {
            toast.level = ToastLevel::Error;
            toast.text = "The apply was not taken back: {}"_format(result.error);
            return toast;
        }
        toast.level = result.notes.empty() ? ToastLevel::Success : ToastLevel::Warning;
        toast.text = "Took back the apply to {}"_format(JoinFiles(result.files));
        for (const String& note : result.notes) {
            toast.text += ". {}"_format(note);
        }
        return toast;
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
