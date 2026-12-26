#include "ImGuiPropertyVisitor.h"

#include <BECore/Scene/IComponent.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Values/Explain/ValueContextRegistry.h>
#include <BECore/Values/Explain/ValueExplain.h>
#include <Widgets/AssetBrowser/AssetDrag.h>
#include <Widgets/EditorLayout/EditorControls.h>
#include <Widgets/Feedback/AgentChanges.h>
#include <Widgets/Feedback/ToastEvents.h>
#include <Widgets/Feedback/TouchFlashDraw.h>
#include <Widgets/Feedback/TouchHighlights.h>
#include <Widgets/FieldDrawers/AssetPicker.h>
#include <Widgets/FieldDrawers/FieldDrawers.h>
#include <Widgets/FieldDrawers/NodePicker.h>
#include <Widgets/Icons/IconsLucide.h>
#include <Widgets/ImGuiTextInput.h>
#include <Widgets/ImGuiTheme.h>
#include <Widgets/SceneEditor/ComponentBaseline.h>
#include <Widgets/SceneEditor/DefaultMarkDraw.h>
#include <Widgets/SceneEditor/FieldTooltips.h>
#include <cfloat>
#include <imgui.h>
#include <imgui_internal.h>

namespace BECore {

    namespace {

        /// Room for a list's label, `name (size)###id`
        constexpr size_t kListLabelSize = 160;
        /// Room for a button id, a hidden label or an alternative's index
        constexpr size_t kIdSize = 32;
        /// The longest map key the key field takes
        constexpr size_t kNewKeySize = 128;

        /**
         * @brief The text typed into the key field of a map, kept between frames (the visitor is made again every frame)
         *
         * One draft for all maps: it belongs to the key field typed in last (`owner`, the field's ImGui id); every other
         * map's field shows empty until typed in, which takes the draft over.
         */
        struct NewKeyDraft {
            ImGuiID owner = 0;
            char text[kNewKeySize] = {};
        };

        NewKeyDraft& GetNewKeyDraft() {
            static NewKeyDraft draft;
            return draft;
        }

        /// Ahead of the text field of a content file, unless it is `readonly`: the picker, which the field makes room for. @p tooltip is the field's
        Optional<PoolString> PickAsset(const FieldAttributes& attributes, StringView name, int id, StringView current, const char* tooltip) {
            if (attributes.asset == AssetKind::None || attributes.readOnly) {
                return {};
            }
            char button[128];
            WritePickerButtonId(button, name, id);
            const float width = ImGui::CalcItemWidth();
            const Optional<PoolString> picked = DrawAssetPicker(button, attributes.asset, current);
            // Appends to the picture in the button's tooltip
            WrappedItemTooltip(tooltip);
            ContinueFieldAfterPicker(width);
            return picked;
        }

        /// Draws the widgets of one field disabled when the field is `readonly`
        class DisabledScope {
        public:
            explicit DisabledScope(const FieldAttributes& attributes) : _disabled(attributes.readOnly) {
                if (_disabled) {
                    ImGui::BeginDisabled();
                }
            }
            ~DisabledScope() {
                if (_disabled) {
                    ImGui::EndDisabled();
                }
            }
            DisabledScope(const DisabledScope&) = delete;
            DisabledScope& operator=(const DisabledScope&) = delete;

        private:
            bool _disabled;
        };

        /// The trace as a tree of `label = value`, a node's children under it; stops at `kMaxFormattedLines` because a node several parents read is drawn under each
        void DrawTraceNode(const ProgramTrace& trace, uint32_t index, uint32_t& drawn) {
            if (index >= trace.nodes.size() || drawn >= kMaxFormattedLines) {
                return;
            }
            const TraceNode& node = trace.nodes[index];
            const Span<const uint32_t> children = trace.Children(node);
            const String text = Format("{} = {}", node.label, FormatNodeValue(node));
            ImGui::PushID(static_cast<int>(drawn++));
            const ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_DefaultOpen | (children.empty() ? ImGuiTreeNodeFlags_Leaf : ImGuiTreeNodeFlags_None);
            if (ImGui::TreeNodeEx(text.c_str(), flags)) {
                for (const uint32_t child : children) {
                    DrawTraceNode(trace, child, drawn);
                }
                ImGui::TreePop();
            }
            ImGui::PopID();
        }

        void DrawExplanation(const ValueExplanation& explanation) {
            if (explanation.hasValue) {
                ImGui::Text("= %s", explanation.valueText.c_str());
            } else {
                ImGui::TextDisabled("%s", explanation.why.c_str());
            }
            if (explanation.trace.root != kNoTraceNode) {
                uint32_t drawn = 0;
                DrawTraceNode(explanation.trace, explanation.trace.root, drawn);
                if (explanation.trace.truncated) {
                    ImGui::TextDisabled("(the trace is cut)");
                }
            }
        }

    }  // namespace

    const FieldAttributes& ImGuiPropertyVisitor::CurrentField() const {
        static constexpr FieldAttributes kNone{};
        return _fields.empty() ? kNone : _fields.back();
    }

    void ImGuiPropertyVisitor::BeginField(const FieldAttributes& attributes) {
        if (_fields.empty()) {
            const ImVec2 position = ImGui::GetCursorScreenPos();
            _fieldLeft = position.x;
            _fieldTop = position.y;
            _fieldWidth = ImGui::GetContentRegionAvail().x;
            _fieldName = {};
            _fieldEdited = false;
        }
        _fields.push_back(attributes);
    }

    void ImGuiPropertyVisitor::EndField() {
        if (_fields.empty()) {
            return;
        }
        _fields.pop_back();
        _presenceName.reset();
        if (!_fields.empty() || _fieldName.empty()) {
            return;
        }
        // Before the touch mark adds its line: the default mark spans the field alone
        ShowDifference(ImGui::GetCursorScreenPos().y - ImGui::GetStyle().ItemSpacing.y);
        if (!_touches) {
            return;
        }
        if (_fieldEdited) {
            _touches->highlights.Dismiss(_touches->nodeId, _touches->component, _fieldName, _touches->index);
        }
        ShowTouch();
    }

    void ImGuiPropertyVisitor::ShowDifference(float bottom) {
        for (const ComponentFieldDifference& difference : _differences) {
            if (difference.field == _fieldName && DrawDefaultMark(difference, _fieldLeft, _fieldTop, bottom)) {
                _resetRequest = difference.field;
            }
        }
    }

    int ImGuiPropertyVisitor::NextId(StringView name) {
        if (_fields.size() == 1 && _fieldName.empty()) {
            _fieldName = name;
        }
        return _idCounter++;
    }

    float ImGuiPropertyVisitor::TrailingRoom() const {
        return _lists.empty() ? 0.0f : ImGui::GetFrameHeight() + ImGui::GetStyle().ItemSpacing.x;
    }

    void ImGuiPropertyVisitor::NameValue(StringView name, const char* tooltip) {
        if (!AreNamesOnLeft()) {
            return;
        }
        if (_presenceName) {
            _presenceName.reset();
            ImGui::SetNextItemWidth(-(TrailingRoom() + FLT_MIN));
            return;
        }
        BeginNamedValue(name, TrailingRoom(), tooltip);
    }

    bool ImGuiPropertyVisitor::Edited(bool changed) {
        _fieldEdited |= changed;
        return changed;
    }

    const char* ImGuiPropertyVisitor::HelpText() const {
        if (_help == nullptr || _fields.size() != 1 || _fieldName.empty()) {
            return nullptr;
        }
        const char* const text = _help->Of(_fieldName);
        return *text != '\0' ? text : nullptr;
    }

    const char* ImGuiPropertyVisitor::TooltipText(const FieldAttributes& attributes) const {
        if (const char* const help = HelpText()) {
            return help;
        }
        // A string literal of the generated code, so the view ends with a null
        return attributes.tooltip.empty() ? nullptr : attributes.tooltip.data();
    }

    bool ImGuiPropertyVisitor::VisitCustom(StringView name, FieldTypeId type, void* value, bool& changed) {
        const FieldAttributes& attributes = CurrentField();
        ErasedFieldDrawer* const drawer = FindFieldDrawer(type, attributes.drawer);
        if (drawer == nullptr) {
            return false;
        }
        const DisabledScope disabled(attributes);
        const int id = NextId(name);
        const FieldDrawerContext context{name, id, attributes, TooltipText(attributes)};
        // The pushed id keeps apart what a drawer labels alike in two values; the group is the one item the tooltip is shown over
        ImGui::PushID(id);
        ImGui::BeginGroup();
        // The group's tooltip below covers the name too
        NameValue(name, nullptr);
        changed = Edited((*drawer)(context, value));
        ImGui::EndGroup();
        ImGui::PopID();
        // ImGui times the tooltip of one item a frame, the one asked about last. So the group is asked about under the id of the drawer's item
        // that asked, or that item's own tooltip would never open; this text is then appended to it
        if (ImGuiContext& imgui = *ImGui::GetCurrentContext(); imgui.HoverItemDelayId != 0) {
            imgui.LastItemData.ID = imgui.HoverItemDelayId;
        }
        WrappedItemTooltip(context.tooltip);
        return true;
    }

    void ImGuiPropertyVisitor::FieldTooltip(const FieldAttributes& attributes) const {
        if (const char* const help = HelpText()) {
            WrappedItemTooltip(help);
        } else if (!attributes.tooltip.empty()) {
            // A string literal of the generated code, so the view ends with a null
            ItemTooltip(attributes.tooltip.data());
        }
    }

    template <typename T>
    bool ImGuiPropertyVisitor::VisitNumber(StringView name, T& value, int dataType) {
        if (bool changed = false; VisitNamed(name, value, changed)) {
            return changed;
        }
        constexpr FieldPresentation::NumberKind kind = std::is_floating_point_v<T> ? FieldPresentation::NumberKind::Float : FieldPresentation::NumberKind::Integer;
        // The id first: the first widget of a top-level field is what names it for its help
        char id[kIdSize];
        snprintf(id, sizeof(id), "%d", NextId(name));
        FieldPresentation::Presentation presentation = FieldPresentation::Describe(CurrentField(), kind);
        if (const char* const help = HelpText()) {
            presentation.tooltip = help;
        }
        const NumberNamePlace place{.drawn = _presenceName, .trailing = TrailingRoom()};
        _presenceName.reset();
        return Edited(DrawNumber(name, id, presentation, value, dataType, place));
    }

    void ImGuiPropertyVisitor::ShowTouch() const {
        const float bottom = ImGui::GetCursorScreenPos().y - ImGui::GetStyle().ItemSpacing.y;
        const float alpha = _touches->highlights.FieldAlpha(_touches->nodeId, _touches->component, _fieldName, _touches->index);
        FillRectWithTouchFlash({_fieldLeft, _fieldTop}, {_fieldLeft + _fieldWidth, bottom}, alpha);
        // A pending change says more than who touched the field, so the field has its lines alone
        bool pending = false;
        if (_touches->changes != nullptr) {
            _touches->changes->ForEachFieldChange(_touches->nodeId, _touches->component, _touches->index, [this, bottom, &pending](const AgentChangeRow& row) {
                const StringView path(row.field);
                if (AgentTopField(path) != _fieldName) {
                    return;
                }
                if (!pending) {
                    DrawRowMark(RowMark::Agent, _fieldTop, bottom);
                    pending = true;
                }
                StringView inside = path.substr(_fieldName.size());
                if (inside.starts_with(".")) {
                    inside.remove_prefix(1);
                }
                DrawPendingMark(row, inside);
            });
        }
        if (pending) {
            return;
        }
        if (const ControlClient* client = _touches->highlights.FindMark(_touches->nodeId, _touches->component, _fieldName, _touches->index)) {
            DrawRowMark(RowMark::Agent, _fieldTop, bottom);
            DrawTouchMark(*client, _fieldName);
        }
    }

    bool ImGuiPropertyVisitor::Visit(StringView name, bool& value) {
        if (bool changed = false; VisitNamed(name, value, changed)) {
            return changed;
        }
        const FieldAttributes& attributes = CurrentField();
        const DisabledScope disabled(attributes);
        char label[128];
        WriteFieldLabel(label, name, NextId(name));
        NameValue(name, TooltipText(attributes));
        const bool changed = ImGui::Checkbox(label, &value);
        FieldTooltip(attributes);
        return Edited(changed);
    }

    bool ImGuiPropertyVisitor::Visit(StringView name, int8_t& value) {
        return VisitNumber(name, value, ImGuiDataType_S8);
    }

    bool ImGuiPropertyVisitor::Visit(StringView name, uint8_t& value) {
        return VisitNumber(name, value, ImGuiDataType_U8);
    }

    bool ImGuiPropertyVisitor::Visit(StringView name, int16_t& value) {
        return VisitNumber(name, value, ImGuiDataType_S16);
    }

    bool ImGuiPropertyVisitor::Visit(StringView name, uint16_t& value) {
        return VisitNumber(name, value, ImGuiDataType_U16);
    }

    bool ImGuiPropertyVisitor::Visit(StringView name, int32_t& value) {
        return VisitNumber(name, value, ImGuiDataType_S32);
    }

    bool ImGuiPropertyVisitor::Visit(StringView name, uint32_t& value) {
        return VisitNumber(name, value, ImGuiDataType_U32);
    }

    bool ImGuiPropertyVisitor::Visit(StringView name, int64_t& value) {
        return VisitNumber(name, value, ImGuiDataType_S64);
    }

    bool ImGuiPropertyVisitor::Visit(StringView name, uint64_t& value) {
        return VisitNumber(name, value, ImGuiDataType_U64);
    }

    bool ImGuiPropertyVisitor::Visit(StringView name, float& value) {
        return VisitNumber(name, value, ImGuiDataType_Float);
    }

    bool ImGuiPropertyVisitor::Visit(StringView name, double& value) {
        return VisitNumber(name, value, ImGuiDataType_Double);
    }

    bool ImGuiPropertyVisitor::Visit(StringView name, PoolString& value) {
        if (bool changed = false; VisitNamed(name, value, changed)) {
            return changed;
        }
        return EditText(name, value, CurrentField());
    }

    bool ImGuiPropertyVisitor::EditText(StringView name, PoolString& value, const FieldAttributes& attributes) {
        const DisabledScope disabled(attributes);
        const int id = NextId(name);
        char label[128];
        WriteFieldLabel(label, name, id);
        NameValue(name, TooltipText(attributes));
        const Optional<PoolString> picked = PickAsset(attributes, name, id, value.ToStringView(), TooltipText(attributes));

        // The pool takes a name when it is committed, never what is typed on the way
        const Optional<StringView> typed = InputCommittedText(label, &value, value.ToStringView());
        const Optional<AssetDragPayload> dropped = AcceptAssetDrop(attributes.asset);
        FieldTooltip(attributes);
        if (dropped) {
            value = PoolString::Intern(StringView(dropped->path));
            return Edited(true);
        }
        if (picked) {
            value = *picked;
            return Edited(true);
        }
        if (typed) {
            value = PoolString::Intern(*typed);
        }
        return Edited(typed.has_value());
    }

    bool ImGuiPropertyVisitor::VisitReference(StringView name, const ReferenceInfo& info, PoolString& text) {
        if (bool changed = false; VisitNamed(name, text, changed)) {
            return changed;
        }
        if (info.target == ReferenceTarget::Asset) {
            FieldAttributes attributes = CurrentField();
            // `Other` is no kind of file a picker can list
            if (info.assetKind != AssetKind::Other) {
                attributes.asset = info.assetKind;
            }
            return EditText(name, text, attributes);
        }
        return _references != nullptr ? EditNodeReference(name, info, text) : EditText(name, text, CurrentField());
    }

    bool ImGuiPropertyVisitor::EditNodeReference(StringView name, const ReferenceInfo& info, PoolString& text) {
        const FieldAttributes& attributes = CurrentField();
        const DisabledScope disabled(attributes);
        const int id = NextId(name);
        char label[128];
        WriteFieldLabel(label, name, id);
        const bool wantsComponent = info.target == ReferenceTarget::Component;
        const StringView componentType = wantsComponent ? info.typeName : StringView{};
        const SceneNode* const target = text.Empty() ? nullptr : FindReferencedNode(_references->owner, text.ToStringView());

        NameValue(name, TooltipText(attributes));
        Optional<SceneNode*> picked;
        if (!attributes.readOnly) {
            const SceneNode* root = &_references->owner;
            while (root->GetParent() != nullptr) {
                root = root->GetParent();
            }
            char button[128];
            WritePickerButtonId(button, name, id);
            const float width = ImGui::CalcItemWidth();
            picked = DrawNodeReferencePicker(button, *root, target, componentType);
            WrappedItemTooltip(TooltipText(attributes));
            ContinueFieldAfterPicker(width);
        }
        const Optional<StringView> typed = InputCommittedText(label, &text, text.ToStringView());
        FieldTooltip(attributes);

        bool cleared = false;
        if (!text.Empty()) {
            const ImVec4& warning = GetImGuiPalette().warning;
            if (AreNamesOnLeft()) {
                BeginNamedValue({});
            }
            ImGui::AlignTextToFramePadding();
            if (target == nullptr) {
                ImGui::TextColored(warning, "Missing: no node has this id");
            } else if (wantsComponent && !target->GetComponent(componentType)) {
                ImGui::TextColored(warning, "Missing: '%s' has no %.*s", target->GetName().CStr(), static_cast<int>(componentType.size()), componentType.data());
            } else {
                ImGui::TextDisabled("-> %s", target->GetName().Empty() ? "(unnamed)" : target->GetName().CStr());
            }
            if (!attributes.readOnly) {
                ImGui::SameLine();
                char clear[kIdSize];
                snprintf(clear, sizeof(clear), "clear_reference%d", id);
                cleared = IconButton(ICON_LC_UNLINK, "Clear the reference", clear);
            }
        }

        if (picked && *picked != nullptr) {
            const Optional<PoolString> made = _references->makeText(**picked);
            if (made) {
                text = *made;
            } else {
                const String why = "No reference from here can name '{}': it or its instance is locked or generated, or a nearer id hides it"_format((*picked)->GetName().CStr());
                LOG_WARNING("Inspector: {}", why);
                EditorToastEvent::Emit(ToastLevel::Warning, why);
            }
            return Edited(made.has_value());
        }
        if (picked || cleared) {
            text = PoolString{};
            return Edited(true);
        }
        if (typed) {
            text = PoolString::Intern(*typed);
        }
        return Edited(typed.has_value());
    }

    bool ImGuiPropertyVisitor::Visit(StringView name, String& value) {
        if (bool changed = false; VisitNamed(name, value, changed)) {
            return changed;
        }
        const FieldAttributes& attributes = CurrentField();
        const DisabledScope disabled(attributes);
        const int id = NextId(name);
        char label[128];
        WriteFieldLabel(label, name, id);
        NameValue(name, TooltipText(attributes));
        const Optional<PoolString> picked = PickAsset(attributes, name, id, value, TooltipText(attributes));

        const bool changed = InputGrowingText(label, value);
        const Optional<AssetDragPayload> dropped = AcceptAssetDrop(attributes.asset);
        FieldTooltip(attributes);
        if (dropped) {
            value.assign(dropped->path);
            return Edited(true);
        }
        if (picked) {
            const StringView path = picked->ToStringView();
            value.assign(path.data(), path.size());
            return Edited(true);
        }
        return Edited(changed);
    }

    bool ImGuiPropertyVisitor::BeginCompound(StringView name) {
        char label[128];
        // A tree node shows its name itself, unless the name already stands left of the presence check box before it
        snprintf(label, sizeof(label), "%s%.*s##%d", _presenceName ? "##" : "", static_cast<int>(name.size()), name.data(), NextId(name));
        _presenceName.reset();
        const FieldAttributes& attributes = CurrentField();
        const bool open = ImGui::TreeNode(label);
        FieldTooltip(attributes);
        // The node itself stays clickable, so a read-only compound can be opened: its children are the ones disabled
        if (open && attributes.readOnly) {
            ImGui::BeginDisabled();
        }
        return open;
    }

    void ImGuiPropertyVisitor::VisitValueField(StringView /*name*/, const ValueFieldInfo& info) {
        if (info.source.empty()) {
            ImGui::TextDisabled("%.*s", static_cast<int>(info.kind.size()), info.kind.data());
        } else {
            ImGui::TextDisabled("%.*s: %.*s", static_cast<int>(info.kind.size()), info.kind.data(), static_cast<int>(info.source.size()), info.source.data());
        }
        const ExplainContextProvider* provider = ValueContextRegistry::GetInstance().Find(kInspectorContextName);
        if (provider == nullptr || !*provider) {
            return;
        }
        char label[kIdSize];
        snprintf(label, sizeof(label), "Explain##%d", _idCounter++);
        if (!ImGui::TreeNode(label)) {
            return;
        }
        if (const Optional<ExplainContext> context = (*provider)(); context.has_value() && context->declaration != nullptr) {
            ValueExplanation explanation;
            info.explain(context->context, *context->declaration, explanation);
            DrawExplanation(explanation);
        } else {
            ImGui::TextDisabled("no context now");
        }
        ImGui::TreePop();
    }

    bool ImGuiPropertyVisitor::VisitEnum(StringView name, const StringView* enumNames, size_t enumCount, size_t& selectedIndex) {
        const FieldAttributes& attributes = CurrentField();
        const DisabledScope disabled(attributes);
        char label[128];
        WriteFieldLabel(label, name, NextId(name));
        const char* preview = selectedIndex < enumCount ? enumNames[selectedIndex].data() : "";
        bool changed = false;
        NameValue(name, TooltipText(attributes));
        if (ImGui::BeginCombo(label, preview)) {
            for (size_t i = 0; i < enumCount; ++i) {
                bool isSelected = (i == selectedIndex);
                if (ImGui::Selectable(enumNames[i].data(), isSelected)) {
                    selectedIndex = i;
                    changed = true;
                }
                if (isSelected) {
                    ImGui::SetItemDefaultFocus();
                }
            }
            ImGui::EndCombo();
        }
        FieldTooltip(attributes);
        return Edited(changed);
    }

    void ImGuiPropertyVisitor::EndCompound() {
        if (CurrentField().readOnly) {
            ImGui::EndDisabled();
        }
        ImGui::TreePop();
    }

    bool ImGuiPropertyVisitor::BeginList(StringView name, const ListInfo& info) {
        // `###id`: the id leaves out the size, so the node stays open when an element is added or removed
        char label[kListLabelSize];
        snprintf(label, sizeof(label), "%.*s (%zu)###%d", static_cast<int>(name.size()), name.data(), info.size, NextId(name));
        _presenceName.reset();
        const FieldAttributes& attributes = CurrentField();
        const bool open = ImGui::TreeNode(label);
        FieldTooltip(attributes);
        if (!open) {
            return false;
        }
        if (attributes.readOnly) {
            ImGui::BeginDisabled();
        }
        _lists.push_back(OpenList{info.canAdd, info.canRemove, false, false});
        return true;
    }

    void ImGuiPropertyVisitor::EndListElement(size_t index, ListRequest& request) {
        if (_lists.empty()) {
            return;
        }
        // The ids of the buttons are local to the list's tree node, which pushed its id
        char id[kIdSize];
        snprintf(id, sizeof(id), "remove%zu", index);
        ImGui::SameLine();
        ImGui::BeginDisabled(!_lists.back().canRemove);
        if (IconButton(ICON_LC_X, "Remove this element", id)) {
            request = ListRequest{ListAction::Remove, index};
        }
        ImGui::EndDisabled();
    }

    void ImGuiPropertyVisitor::VisitNewKey(String& key) {
        if (_lists.empty()) {
            return;
        }
        NewKeyDraft& draft = GetNewKeyDraft();
        const ImGuiID fieldId = ImGui::GetID("##newKey");
        const bool owned = draft.owner == fieldId;
        char empty[kNewKeySize] = {};
        char* text = owned ? draft.text : empty;
        if (ImGui::InputTextWithHint("##newKey", "new key", text, kNewKeySize) && !owned) {
            memcpy(draft.text, empty, sizeof(draft.text));
            draft.owner = fieldId;
            text = draft.text;
        }
        ItemTooltip("The key of the new entry");
        ImGui::SameLine();
        OpenList& list = _lists.back();
        list.addDrawn = true;
        ImGui::BeginDisabled(text[0] == '\0');
        if (IconButton(ICON_LC_PLUS, "Add an entry under this key", "add")) {
            key.assign(text);
            text[0] = '\0';
            list.addClicked = true;
        }
        ImGui::EndDisabled();
    }

    void ImGuiPropertyVisitor::EndList(ListRequest& request) {
        if (!_lists.empty()) {
            const OpenList list = _lists.back();
            _lists.pop_back();
            if (!list.addDrawn) {
                ImGui::BeginDisabled(!list.canAdd);
                if (IconButton(ICON_LC_PLUS, "Add an element", "add")) {
                    request.action = ListAction::Add;
                }
                ImGui::EndDisabled();
            } else if (list.addClicked) {
                request.action = ListAction::Add;
            }
        }
        // The `x` of an element too: the request holds it until the dispatch applies it
        Edited(request.action != ListAction::None);
        EndCompound();
    }

    bool ImGuiPropertyVisitor::VisitPresence(StringView name, bool& present) {
        const FieldAttributes& attributes = CurrentField();
        const DisabledScope disabled(attributes);
        char id[kIdSize];
        snprintf(id, sizeof(id), "##present%d", NextId(name));
        const bool namesOnLeft = AreNamesOnLeft();
        if (namesOnLeft) {
            BeginNamedValue(name, TrailingRoom(), TooltipText(attributes));
            _presenceName = NumberNameRect{ImGui::GetItemRectMin(), ImGui::GetItemRectMax()};
        }
        const bool changed = Edited(ImGui::Checkbox(id, &present));
        ItemTooltip(present ? "Holds a value: clear to remove it" : "Holds no value: check to add one");
        // The value, when there is one, is drawn on this row after the checkbox; without one the name stands there, unless it has its column
        if (present || !namesOnLeft) {
            ImGui::SameLine(0.0f, ImGui::GetStyle().ItemInnerSpacing.x);
        }
        if (!present) {
            _presenceName.reset();
            if (!namesOnLeft) {
                ImGui::TextDisabled("%.*s", static_cast<int>(name.size()), name.data());
                FieldTooltip(attributes);
            }
        }
        return changed;
    }

    bool ImGuiPropertyVisitor::VisitAlternative(StringView /*name*/, size_t count, size_t& index) {
        const FieldAttributes& attributes = CurrentField();
        const DisabledScope disabled(attributes);
        char label[kIdSize];
        WriteFieldLabel(label, "alternative", _idCounter++);
        NameValue("alternative", TooltipText(attributes));
        char preview[kIdSize];
        snprintf(preview, sizeof(preview), "%zu", index);
        bool changed = false;
        if (ImGui::BeginCombo(label, preview)) {
            char item[kIdSize];
            for (size_t i = 0; i < count; ++i) {
                snprintf(item, sizeof(item), "%zu", i);
                const bool isSelected = i == index;
                if (ImGui::Selectable(item, isSelected)) {
                    changed = i != index;
                    index = i;
                }
                if (isSelected) {
                    ImGui::SetItemDefaultFocus();
                }
            }
            ImGui::EndCombo();
        }
        FieldTooltip(attributes);
        return Edited(changed);
    }

}  // namespace BECore
