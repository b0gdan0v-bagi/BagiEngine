#include "HierarchyPanel.h"

#include <BECore/Reflection/AbstractFactory.h>
#include <BECore/Scene/IComponent.h>
#include <BECore/Scene/NodeFileEdit/NodeFileFromNode.h>
#include <BECore/Scene/Scene.h>
#include <Widgets/EditorLayout/ComponentCategories.h>
#include <Widgets/EditorLayout/EditorControls.h>
#include <Widgets/EditorLayout/IconTable.h>
#include <Widgets/Feedback/AgentChanges.h>
#include <Widgets/Feedback/TouchFlashDraw.h>
#include <Widgets/Feedback/TouchHighlights.h>
#include <Widgets/Icons/IconsLucide.h>
#include <Widgets/ImGuiTheme.h>
#include <Widgets/Viewport/ViewportGizmos.h>
#include <imgui.h>

namespace BECore {

    namespace {

        constexpr const char* kNodePayload = "BE_SCENE_NODE";
        constexpr float kDropLineThickness = 2.0f;
        constexpr float kDropBoxRounding = 3.0f;
        constexpr int kToggleCount = 2;  // the eye and the lock at the right edge of a row

        bool IsLocked(const SceneNode& node) {
            return node.HasEditorFlag(EditorFlags::Locked);
        }

        // The width the eye and the lock take at the right edge of a row (a rename field leaves it free)
        float ToggleStripWidth() {
            return static_cast<float>(kToggleCount) * ImGui::GetFrameHeight() + static_cast<float>(kToggleCount - 1) * ImGui::GetStyle().ItemSpacing.x;
        }

        void ToggleFlag(SceneNode& node, EditorFlags flag) {
            const EditorFlags flags = node.GetEditorFlags();
            node.SetEditorFlags(node.HasEditorFlag(flag) ? (flags & ~flag) : (flags | flag));
        }

        /// What submits a row's items while it lives: rows touch, and a finger's extra padding does not hand the bottom of a row to the one below
        class ScopedRowPitch {
        public:
            ScopedRowPitch() : _extraPadding(ImGui::GetStyle().TouchExtraPadding.y) {
                ImGui::PushStyleVarY(ImGuiStyleVar_ItemSpacing, 0.0f);
                ImGui::GetStyle().TouchExtraPadding.y = 0.0f;
            }

            ~ScopedRowPitch() {
                ImGui::GetStyle().TouchExtraPadding.y = _extraPadding;
                ImGui::PopStyleVar();
            }

            ScopedRowPitch(const ScopedRowPitch&) = delete;
            ScopedRowPitch& operator=(const ScopedRowPitch&) = delete;

        private:
            float _extraPadding;
        };

        /// Where the eye and the lock of a row stand, and which of them it draws
        struct RowToggles {
            ImVec2 eye;
            ImVec2 lock;
            bool showsEye = false;
            bool showsLock = false;

            [[nodiscard]] bool IsUnderPointer() const {
                const ImVec2 size(ImGui::GetFrameHeight(), ImGui::GetFrameHeight());
                const auto holds = [size](ImVec2 min) { return ImGui::IsMouseHoveringRect(min, ImVec2(min.x + size.x, min.y + size.y)); };
                return ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem) && ((showsEye && holds(eye)) || (showsLock && holds(lock)));
            }
        };

        /**
         * @brief The toggles of the row about to be drawn at the cursor: both while it is pointed at, else those of the flags the node has
         *
         * A finger points at nothing before it presses, so for it, and in the Touch size profile, a selected row counts as pointed at
         */
        RowToggles PlaceToggles(const SceneNode& node, bool selected) {
            const ImVec2 min = ImGui::GetCursorScreenPos();
            const ImVec2 max(min.x + ImGui::GetContentRegionAvail().x, min.y + ImGui::GetFrameHeight());
            const bool finger = ImGui::GetIO().MouseSource == ImGuiMouseSource_TouchScreen;
            const bool hovered = !finger && ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem) && ImGui::IsMouseHoveringRect(min, max);
            const bool reached = hovered || (selected && (finger || GetActiveImGuiSizeProfile() == ImGuiSizeProfile::Touch));

            RowToggles toggles;
            toggles.eye = ImVec2(max.x - ToggleStripWidth(), min.y);
            toggles.lock = ImVec2(max.x - ImGui::GetFrameHeight(), min.y);
            toggles.showsEye = reached || node.HasEditorFlag(EditorFlags::Hidden);
            toggles.showsLock = reached || IsLocked(node);
            return toggles;
        }

        // The eye and the lock of a row, drawn over its right edge. They change editor state only: the scene is not dirty, nothing is saved
        void DrawToggles(SceneNode& node, const void* rowId, const RowToggles& toggles) {
            const ScopedRowPitch pitch;
            ImGui::PushID(rowId);
            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
            if (toggles.showsEye) {
                ImGui::SetCursorScreenPos(toggles.eye);
                const bool hidden = node.HasEditorFlag(EditorFlags::Hidden);
                if (IconButton(hidden ? ICON_LC_EYE_OFF : ICON_LC_EYE, hidden ? "Show in the editor" : "Hide in the editor", "##hide")) {
                    ToggleFlag(node, EditorFlags::Hidden);
                }
            }
            if (toggles.showsLock) {
                ImGui::SetCursorScreenPos(toggles.lock);
                const bool locked = IsLocked(node);
                if (IconButton(locked ? ICON_LC_LOCK : ICON_LC_LOCK_OPEN, locked ? "Unlock in the editor" : "Lock in the editor", "##lock")) {
                    ToggleFlag(node, EditorFlags::Locked);
                }
            }
            ImGui::PopStyleColor();
            ImGui::PopID();
        }

        bool FilterIsOn(const HierarchyState& state) {
            return HierarchyModel::IsFilterActive(state.searchBuffer, state.componentType);
        }

        void DrawRenameField(HierarchyState& state, SceneNode& node) {
            const ScopedRowPitch pitch;
            ImGui::SameLine();
            ImGui::SetNextItemWidth(-(ToggleStripWidth() + ImGui::GetStyle().ItemSpacing.x));
            if (state.renameFocus) {
                ImGui::SetKeyboardFocusHere();
                state.renameFocus = false;
            }
            const bool entered = ImGui::InputText("##rename", state.renameBuffer, sizeof(state.renameBuffer), ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll);
            // Enter commits; Escape and a click elsewhere end the field without a change. The name is interned only here
            if (entered && HierarchyModel::ValidateName(state.renameBuffer)) {
                state.pending = {HierarchyModel::OperationKind::Rename, &node, nullptr, 0, PoolString::Intern(StringView(state.renameBuffer))};
            }
            if (entered || ImGui::IsItemDeactivated()) {
                state.renameTarget = nullptr;
            }
        }

        void DrawAddComponentMenu(HierarchyState& state, SceneNode& node, bool enabled) {
            // Told to BeginMenu itself: a BeginDisabled() around it does not keep a hover from opening the submenu
            if (!ImGui::BeginMenu(ICON_LC_PUZZLE " Add Component", enabled)) {
                return;
            }
            const auto& factory = AbstractFactory<IComponent>::GetInstance();
            for (const auto& meta : factory.GetRegisteredTypes()) {
                char label[HierarchyModel::kComponentLabelSize];
                HierarchyModel::FormatComponentLabel(meta, label);
                if (ImGui::MenuItem(label)) {
                    if (IntrusivePtr<IComponent> component = factory.Create(meta)) {
                        state.pending = {HierarchyModel::OperationKind::AddComponent, &node, nullptr, 0, {}, eastl::move(component)};
                    }
                }
            }
            ImGui::EndMenu();
        }

        /// The reason as the tooltip of the item just drawn, which is disabled when there is one
        void RefusalTooltip(StringView refusal) {
            if (!refusal.empty() && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
                ImGui::SetTooltip("%.*s", static_cast<int>(refusal.size()), refusal.data());
            }
        }

        // Asks the widget for the dialog; the reason a node cannot become a node file is the tooltip of the disabled item. It is made while the menu is open only
        void DrawNewNodeFileItem(HierarchyState& state, SceneNode& node) {
            const Scene* const scene = node.TryGetScene();
            const std::expected<void, String> allowed = scene != nullptr ? CheckNodeForFile(*scene, node) : std::expected<void, String>(std::unexpected(String("it is not in a scene")));
            if (ImGui::MenuItem(ICON_LC_PACKAGE_PLUS " New Node File...", nullptr, false, allowed.has_value())) {
                state.newNodeFileNode = &node;
            }
            if (!allowed && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
                ImGui::SetTooltip("%s", allowed.error().c_str());
            }
        }

        void DrawContextMenu(HierarchyState& state, SceneNode& node, bool selected) {
            if (!ImGui::BeginPopupContextItem()) {
                return;
            }
            const bool isRoot = node.GetParent() == nullptr;
            // A refused node is read-only: nothing is added to it, renamed or deleted (a copy of a locked one is allowed)
            const StringView refusal = HierarchyModel::EditRefusal(node);
            const StringView copyRefusal = HierarchyModel::IsRefusedAsGenerated(node) ? refusal : StringView{};
            if (ImGui::MenuItem(ICON_LC_FOLDER_PLUS " Add Child", nullptr, false, refusal.empty())) {
                state.addNodeRequested = true;
                state.addNodeParent = &node;
            }
            RefusalTooltip(refusal);
            const StringView componentRefusal = HierarchyModel::ComponentRefusal(node);
            DrawAddComponentMenu(state, node, componentRefusal.empty());
            RefusalTooltip(componentRefusal);
            ImGui::Separator();
            if (ImGui::MenuItem(ICON_LC_PENCIL " Rename", "F2", false, !isRoot && refusal.empty())) {
                HierarchyPanel::BeginRename(state, node);
            }
            RefusalTooltip(refusal);
            if (ImGui::MenuItem(ICON_LC_COPY " Duplicate", "Ctrl+D", false, !isRoot && copyRefusal.empty())) {
                state.pending = {HierarchyModel::OperationKind::Duplicate, &node, nullptr, 0};
            }
            RefusalTooltip(copyRefusal);
            if (ImGui::MenuItem(ICON_LC_TRASH_2 " Delete", "Del", false, !isRoot && refusal.empty())) {
                // The chord beside the item takes the whole selection, so on a selected row the item does too
                if (selected) {
                    state.deleteRequested = true;
                } else {
                    state.pending = {HierarchyModel::OperationKind::Delete, &node, nullptr, 0};
                }
            }
            RefusalTooltip(refusal);
            DrawNewNodeFileItem(state, node);
            ImGui::EndPopup();
        }

        // The drop line (before, after) or box (into) of a drag over the row just drawn, in the accent colour
        void DrawDropMark(HierarchyModel::DropPlace place) {
            const ImVec2 min = ImGui::GetItemRectMin();
            const ImVec2 max = ImGui::GetItemRectMax();
            const ImU32 color = ImGui::GetColorU32(GetImGuiPalette().accent);
            ImDrawList* drawList = ImGui::GetWindowDrawList();
            switch (place) {
                case HierarchyModel::DropPlace::Before:
                    drawList->AddLine(ImVec2(min.x, min.y), ImVec2(max.x, min.y), color, kDropLineThickness);
                    break;
                case HierarchyModel::DropPlace::After:
                    drawList->AddLine(ImVec2(min.x, max.y), ImVec2(max.x, max.y), color, kDropLineThickness);
                    break;
                case HierarchyModel::DropPlace::Into:
                    drawList->AddRect(min, max, color, kDropBoxRounding, ImDrawFlags_None, kDropLineThickness);
                    break;
            }
        }

        // The row just drawn as the source and the target of a drag. A move waits in state.pending
        void HandleDragDrop(HierarchyState& state, SceneNode& node, bool filterOn) {
            if (filterOn) {
                // The shown order is not the real one, so a drop could not mean what the line says
                if (ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Left)) {
                    ImGui::SetTooltip("Drag and drop is off while a filter is on");
                }
                return;
            }
            if (node.GetParent() != nullptr && HierarchyModel::EditRefusal(node).empty() && ImGui::BeginDragDropSource(ImGuiDragDropFlags_SourceNoHoldToOpenOthers)) {
                const uint64_t dragged = node.GetRuntimeId();
                ImGui::SetDragDropPayload(kNodePayload, &dragged, sizeof(dragged));
                ImGui::Text("%s %s", IconOfNode(node), node.GetName().CStr());
                ImGui::EndDragDropSource();
            }
            if (state.dragNode == nullptr || !ImGui::BeginDragDropTarget()) {
                return;
            }
            const ImVec2 min = ImGui::GetItemRectMin();
            const float height = ImGui::GetItemRectMax().y - min.y;
            const float fraction = height > 0.0f ? (ImGui::GetMousePos().y - min.y) / height : 0.0f;
            const HierarchyModel::DropPlace place = HierarchyModel::ClassifyDropPlace(fraction);
            if (HierarchyModel::CanDrop(*state.dragNode, node, place)) {
                const ImGuiPayload* payload = ImGui::AcceptDragDropPayload(kNodePayload, ImGuiDragDropFlags_AcceptBeforeDelivery | ImGuiDragDropFlags_AcceptNoDrawDefaultRect);
                if (payload != nullptr) {
                    DrawDropMark(place);
                    if (payload->IsDelivery()) {
                        const HierarchyModel::DropTarget target = HierarchyModel::ResolveDrop(*state.dragNode, node, place);
                        state.pending = {HierarchyModel::OperationKind::Move, state.dragNode, target.parent, target.index};
                    }
                }
            } else {
                const SceneNode* const newParent = place == HierarchyModel::DropPlace::Into ? &node : node.GetParent();
                if (newParent != nullptr && HierarchyModel::IsRefusedAsGenerated(*newParent)) {
                    const StringView refusal = HierarchyModel::EditRefusal(*newParent);
                    ImGui::SetTooltip("%.*s", static_cast<int>(refusal.size()), refusal.data());
                }
            }
            ImGui::EndDragDropTarget();
        }

        // The icon of the row just drawn again, in the colour of the node's category. Drawn over the label, so the item keeps its `<glyph> <name>` label
        void TintRowIcon(const SceneNode& node, float rowLeft) {
            if (const Optional<Color> color = CategoryColorOfNode(node)) {
                const ImVec2 position(rowLeft + ImGui::GetTreeNodeToLabelSpacing(), ImGui::GetItemRectMin().y + (ImGui::GetItemRectSize().y - ImGui::GetFontSize()) * 0.5f);
                ImGui::GetWindowDrawList()->AddText(position, IM_COL32(color->r, color->g, color->b, color->a), IconOfNode(node));
            }
        }

        void DrawRow(IHierarchySource& source, HierarchyState& state, HierarchyRow row, bool filterOn, bool ancestorHidden) {
            SceneNode* const node = source.EditableNode(row);
            const size_t childCount = source.GetChildCount(row);

            // FramePadding: a row is a frame high, as high as the toggles over it, so the whole pitch clicks
            ImGuiTreeNodeFlags flags =
                ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_OpenOnDoubleClick | ImGuiTreeNodeFlags_SpanAvailWidth | ImGuiTreeNodeFlags_AllowOverlap | ImGuiTreeNodeFlags_FramePadding;
            if (childCount == 0) {
                flags |= ImGuiTreeNodeFlags_Leaf;
            }
            const bool selected = source.IsSelected(row);
            if (selected) {
                flags |= ImGuiTreeNodeFlags_Selected;
            }
            // A filter opens the path to its matches; an ancestor that is not a match and a hidden node (its own flag or an ancestor's) are dimmed
            const bool hidden = ancestorHidden || source.IsHidden(row);
            const bool dimmed = hidden || (filterOn && !state.filterMatches.IsMatch(row));
            // What the state asks of a node (reveal, scroll, rename) is asked of editable rows only: its pointers are null otherwise
            const bool revealed = node != nullptr && (state.revealNode == node || eastl::find(state.openNodes.begin(), state.openNodes.end(), node) != state.openNodes.end());
            if (revealed || source.IsOnRevealPath(row) || (filterOn && childCount > 0)) {
                ImGui::SetNextItemOpen(true);
            }

            const bool renaming = node != nullptr && state.renameTarget == node;
            if (dimmed) {
                ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyle().Colors[ImGuiCol_TextDisabled]);
            }
            const float rowLeft = ImGui::GetCursorScreenPos().x;
            const void* const id = source.GetId(row);
            const char* const icon = source.GetIcon(row);
            bool isOpen = false;
            RowToggles toggles;
            bool overToggle = false;
            {
                const ScopedSelectedRowHover hover(selected);
                const ScopedRowPitch pitch;
                if (node != nullptr) {
                    toggles = PlaceToggles(*node, selected);
                    overToggle = toggles.IsUnderPointer();
                }
                // Disabled under a toggle, so the press is the button's alone: ImGui lets a row hovered the frame before take it, AllowOverlap or not
                ImGui::PushItemFlag(ImGuiItemFlags_Disabled, overToggle);
                isOpen = renaming ? ImGui::TreeNodeEx(id, flags, "%s", icon) : ImGui::TreeNodeEx(id, flags, "%s %s", icon, source.GetName(row));
                ImGui::PopItemFlag();
            }
            if (dimmed) {
                ImGui::PopStyleColor();
            } else if (node != nullptr) {
                TintRowIcon(*node, rowLeft);
            }
            if (selected) {
                DrawRowMark(RowMark::Selection, ImGui::GetItemRectMin().y, ImGui::GetItemRectMax().y);
            }
            // Touches are recorded for the nodes of this process only
            if (node != nullptr) {
                const TouchHighlights& highlights = TouchHighlights::GetInstance();
                FillItemWithTouchFlash(highlights.NodeAlpha(node->GetRuntimeId()));
                if (highlights.HasNodeMark(node->GetRuntimeId()) || AgentChanges::GetInstance().HasNodeChange(node->GetRuntimeId())) {
                    DrawRowMark(RowMark::Agent, ImGui::GetItemRectMin().y, ImGui::GetItemRectMax().y);
                }
            }
            if (node != nullptr && HierarchyModel::IsRefusedAsGenerated(*node) && ImGui::IsItemHovered()) {
                const StringView refusal = HierarchyModel::EditRefusal(*node);
                ImGui::SetTooltip("%.*s", static_cast<int>(refusal.size()), refusal.data());
            }
            if ((node != nullptr && state.scrollTo == node) || source.IsRevealTarget(row)) {
                ImGui::SetScrollHereY();
                state.scrollTo = nullptr;
            }
            if (!overToggle && IsTreeRowChosen()) {
                const ImGuiIO& io = ImGui::GetIO();
                source.Click(row, (io.KeyCtrl ? kSelectionModifierCtrl : 0) | (io.KeyShift ? kSelectionModifierShift : 0));
            }
            if (node != nullptr) {
                if (renaming) {
                    DrawRenameField(state, *node);
                } else {
                    HandleDragDrop(state, *node, filterOn);
                    DrawContextMenu(state, *node, selected);
                }
                DrawToggles(*node, id, toggles);
            }

            if (isOpen) {
                // No copy of the child list: every change of the tree waits in state.pending until the walk is over
                for (size_t i = 0; i < source.GetChildCount(row); ++i) {
                    const HierarchyRow child = source.GetChild(row, i);
                    if (!filterOn || state.filterMatches.IsShown(child)) {
                        DrawRow(source, state, child, filterOn, hidden);
                    }
                }
                ImGui::TreePop();
            }
        }

        void DrawTypeCombo(const IHierarchySource& source, HierarchyState& state) {
            char preview[HierarchyModel::kComponentLabelSize];
            snprintf(preview, sizeof(preview), "%s %s", ICON_LC_FILTER, state.componentType.empty() ? "Any component" : state.componentType.c_str());
            ImGui::SetNextItemWidth(-1.0f);
            if (!ImGui::BeginCombo("##component_type", preview)) {
                state.typeComboOpen = false;
                ItemTooltip("Show only the nodes that have this component");
                return;
            }
            if (!state.typeComboOpen) {
                // Collected when the combo opens, not every frame
                source.CollectComponentTypes(state.componentTypes);
                state.typeComboOpen = true;
            }
            if (ImGui::Selectable("Any component", state.componentType.empty())) {
                state.componentType.clear();
            }
            for (const String& type : state.componentTypes) {
                if (ImGui::Selectable(type.c_str(), type == state.componentType)) {
                    state.componentType = type;
                }
            }
            ImGui::EndCombo();
        }

        void DrawFilterBar(const IHierarchySource& source, HierarchyState& state) {
            if (state.focusSearch) {
                ImGui::SetKeyboardFocusHere();
                state.focusSearch = false;
            }
            const float clearWidth = ImGui::GetFrameHeight() + ImGui::GetStyle().ItemSpacing.x;
            ImGui::SetNextItemWidth(-clearWidth);
            ImGui::InputTextWithHint("##search", ICON_LC_SEARCH " Search (Ctrl+F)", state.searchBuffer, sizeof(state.searchBuffer));
            ImGui::SameLine();
            ImGui::BeginDisabled(state.searchBuffer[0] == '\0');
            if (IconButton(ICON_LC_X, "Clear the search text", "##clear_search")) {
                state.searchBuffer[0] = '\0';
            }
            ImGui::EndDisabled();
            DrawTypeCombo(source, state);
        }

        // Keys of the focused panel; a text field (rename, the search box) keeps them to itself
        void HandleKeys(HierarchyState& state) {
            if (!ImGui::IsWindowFocused() || ImGui::GetIO().WantTextInput || state.selected == nullptr) {
                return;
            }
            if (ImGui::IsKeyPressed(ImGuiKey_F2, false)) {
                HierarchyPanel::BeginRename(state, *state.selected);
            } else if (DeleteKeyPressed()) {
                state.deleteRequested = true;
            } else if (ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiKey_D)) {
                state.pending = {HierarchyModel::OperationKind::Duplicate, state.selected, nullptr, 0};
            }
        }

        void ApplyPending(Scene& scene, HierarchyState& state, SceneEditHistory& history) {
            const HierarchyModel::Operation operation = state.pending;
            state.pending = {};
            if (operation.kind == HierarchyModel::OperationKind::None) {
                return;
            }
            // Asked before the node may be gone
            const bool deletes = operation.kind == HierarchyModel::OperationKind::Delete;
            const bool lostSelection = deletes && HierarchyModel::IsSelfOrAncestorOf(operation.node, state.selected);
            const bool lostRename = deletes && HierarchyModel::IsSelfOrAncestorOf(operation.node, state.renameTarget);

            const HierarchyModel::OperationResult result = HierarchyModel::ApplyOperation(scene, operation, &history);
            if (!result.changed) {
                return;
            }
            state.revealNode = result.reveal;
            if (deletes) {
                state.nodeRemoved = true;
                state.selected = lostSelection ? nullptr : state.selected;
                state.renameTarget = lostRename ? nullptr : state.renameTarget;
            }
            if (result.created) {
                state.selected = result.created;
            }
        }

        /// The title and the filter bar
        void DrawHead(const IHierarchySource& source, HierarchyState& state) {
            ImGui::TextUnformatted("Hierarchy");
            ImGui::Separator();

            if (ImGui::IsWindowFocused() && ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiKey_F)) {
                state.focusSearch = true;
            }
            DrawFilterBar(source, state);
        }

        void DrawTree(IHierarchySource& source, HierarchyState& state) {
            if (source.IsTruncated()) {
                ImGui::PushStyleColor(ImGuiCol_Text, GetImGuiPalette().warning);
                ImGui::TextWrapped(ICON_LC_TRIANGLE_ALERT " Only a part of the tree is listed");
                ImGui::PopStyleColor();
            }
            const HierarchyRow root = source.GetRoot();
            const bool filterOn = FilterIsOn(state);
            if (filterOn && !state.filterMatches.Collect(source, root, state.searchBuffer, state.componentType)) {
                EmptyState(ICON_LC_SEARCH, "No node matches the filter");
            } else {
                DrawRow(source, state, root, filterOn, false);
                // The rows touch; what follows the tree keeps its distance
                ImGui::Spacing();
            }
            state.revealNode = nullptr;
            state.openNodes.clear();
            state.scrollTo = nullptr;
        }

    }  // namespace

    void HierarchyState::Reset() {
        *this = HierarchyState{};
    }

    void HierarchyState::ForgetNodes() {
        selected = nullptr;
        renameTarget = nullptr;
        renameFocus = false;
        pending = {};
        revealNode = nullptr;
        openNodes.clear();
        scrollTo = nullptr;
        dragNode = nullptr;
        clickedNode = nullptr;
        clickModifiers = 0;
        deleteRequested = false;
        addNodeRequested = false;
        addNodeParent = nullptr;
        newNodeFileNode = nullptr;
    }

    namespace HierarchyPanel {

        bool Reveal(Scene& active, HierarchyState& state, const Scene* scene, const SceneNode* node) {
            if (scene != &active) {
                return false;
            }
            SceneNode* const live = HierarchyModel::FindNode(active.GetRootNode(), node);
            if (live == nullptr) {
                return false;
            }
            state.selected = live;
            state.renameTarget = nullptr;
            HierarchyModel::AncestorsOf(*live, state.openNodes);
            state.scrollTo = live;
            const SceneSelection none;
            const LocalHierarchySource source(active, state, none);
            ClearHidingFilter(source, state, LocalHierarchySource::RowOf(*live));
            return true;
        }

        void ClearHidingFilter(const IHierarchySource& source, HierarchyState& state, HierarchyRow row) {
            if (FilterIsOn(state) && !HierarchyModel::SubtreeMatchesFilter(source, row, state.searchBuffer, state.componentType)) {
                state.searchBuffer[0] = '\0';
                state.componentType.clear();
            }
        }

        void BeginRename(HierarchyState& state, SceneNode& node) {
            if (!HierarchyModel::EditRefusal(node).empty() || node.GetParent() == nullptr) {
                return;
            }
            // The field would show the name cut, and Enter would give the node that
            if (node.GetName().Length() > HierarchyModel::kMaxNodeNameLength) {
                LOG_WARNING("[HierarchyPanel] '{}' is not renamed: its name is longer than the {} bytes an edit gives a node", node.GetName().ToStringView(), HierarchyModel::kMaxNodeNameLength);
                return;
            }
            state.renameTarget = &node;
            state.renameFocus = true;
            snprintf(state.renameBuffer, sizeof(state.renameBuffer), "%s", node.GetName().CStr());
        }

        void Draw(IHierarchySource& source, HierarchyState& state) {
            DrawHead(source, state);
            DrawTree(source, state);
        }

        void Draw(Scene& scene, HierarchyState& state, const SceneSelection& selection, SceneEditHistory& history) {
            // Anything may have removed them since the last draw, and what is below reads them, not only compares
            const auto live = [&scene](const SceneNode* node) { return node != nullptr ? HierarchyModel::FindNode(scene.GetRootNode(), node) : nullptr; };
            state.selected = live(state.selected);
            state.renameTarget = live(state.renameTarget);
            state.dragNode = nullptr;
            if (const ImGuiPayload* payload = ImGui::GetDragDropPayload(); payload != nullptr && payload->IsDataType(kNodePayload)) {
                state.dragNode = FindNodeByRuntimeId(scene.GetRootNode(), *static_cast<const uint64_t*>(payload->Data));
            }

            LocalHierarchySource source(scene, state, selection);
            DrawHead(source, state);
            HandleKeys(state);
            DrawTree(source, state);
            ApplyPending(scene, state, history);

            ImGui::Separator();
            SceneNode* const parent = state.selected;
            const StringView addRefusal = HierarchyModel::EditRefusal(parent != nullptr ? *parent : scene.GetRootNode());
            ImGui::BeginDisabled(!addRefusal.empty());
            const char* const tooltip = parent != nullptr ? "Add a node under the selected node" : "Add a node at the root of the scene";
            if (IconTextButton(ICON_LC_CIRCLE_PLUS, "Add Node", tooltip, -1.0f)) {
                state.addNodeRequested = true;
                state.addNodeParent = parent;
            }
            ImGui::EndDisabled();
            RefusalTooltip(addRefusal);
        }

    }  // namespace HierarchyPanel

}  // namespace BECore
