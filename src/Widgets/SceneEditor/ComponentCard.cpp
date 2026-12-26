#include "ComponentCard.h"

#include <BECore/Clipboard/Clipboard.h>
#include <BECore/Config/StringXmlWriter.h>
#include <BECore/Edit/SceneSnapshot.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Scene/IComponent.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Scene/SceneNodeInstance.h>
#include <Widgets/EditorLayout/ComponentCategories.h>
#include <Widgets/EditorLayout/EditorControls.h>
#include <Widgets/EditorLayout/IconTable.h>
#include <Widgets/Feedback/ToastEvents.h>
#include <Widgets/Feedback/TouchFlashDraw.h>
#include <Widgets/Feedback/TouchHighlights.h>
#include <Widgets/Icons/IconsLucide.h>
#include <Widgets/ImGuiFonts.h>
#include <Widgets/SceneEditor/ComponentDefaults.h>
#include <imgui.h>
#include <imgui_internal.h>

namespace BECore {

    namespace {

        constexpr size_t kHeaderLabelSize = 256;
        /// The instance label is cut to this, so that the id at the end of the header's label always fits the buffer
        constexpr size_t kShownInstanceLength = 160;
        /// The room above a card besides the item spacing, in font sizes: with no frame around a card the gap is what parts it from the one before
        constexpr float kCardGapInFontSizes = 0.4f;
        constexpr const char* kMenuPopup = "##card_actions";
        constexpr const char* kEnabledTooltip = "Component enabled";
        constexpr StringView kCopiedText = "Component copied";
        constexpr const char* kApplyDisabledTooltip = "Nothing of this component was edited here; what code wrote is never applied";
        constexpr StringView kCopyFailedText = "The component was not copied: the clipboard refused it";

        void CopyToClipboard(const IComponent& component) {
            pugi::xml_document document;
            AppendComponentElement(document, component, NodeWriteOptions{.skipDefaults = true});
            StringXmlWriter writer;
            document.first_child().print(writer, "  ");
            while (!writer.text.empty() && writer.text.back() == '\n') {
                writer.text.pop_back();
            }
            if (CoreManager::GetClipboard().SetText(StringView(writer.text.data(), writer.text.size()))) {
                EditorToastEvent::Emit(ToastLevel::Success, kCopiedText);
            } else {
                EditorToastEvent::Emit(ToastLevel::Error, kCopyFailedText);
            }
        }

        /// The class icon of the header just drawn again, in the colour of the category. Drawn over the label, so the item keeps its `<glyph> <name>` label
        void TintHeaderIcon(const ClassMeta& meta, float labelLeft) {
            if (const Optional<Color> color = CategoryColor(meta)) {
                const ScopedHeadingFont font;
                const ImVec2 position(labelLeft, ImGui::GetItemRectMin().y + (ImGui::GetItemRectSize().y - ImGui::GetFontSize()) * 0.5f);
                ImGui::GetWindowDrawList()->AddText(position, IM_COL32(color->r, color->g, color->b, color->a), IconOfClass(meta));
            }
        }

        bool CanReset(ComponentDefaults& defaults, IComponent& component) {
            for (const ComponentFieldDifference& difference : defaults.Compare(component)) {
                if (difference.resettable) {
                    return true;
                }
            }
            return false;
        }

        /// Which of the node's components of its type @p component is, from 0; 0 for one with no node
        uint32_t OrdinalOf(const IComponent& component) {
            const SceneNode* const node = component.TryGetNode();
            return node != nullptr ? ComponentOrdinalOf(*node, component) : 0;
        }

        void FormatHeaderLabel(char (&label)[kHeaderLabelSize], const IComponent& component) {
            const ClassMeta& meta = component.GetTypeMeta();
            const int typeLength = static_cast<int>(meta.typeName.size());
            if (!component.AllowsSeveral()) {
                snprintf(label, kHeaderLabelSize, "%s %.*s##card", IconOfClass(meta), typeLength, meta.typeName.data());
                return;
            }
            // "###" keeps the item's id, and so whether the card is open, while the instance label changes
            const StringView instance = component.GetInstanceLabel();
            if (instance.empty()) {
                snprintf(label, kHeaderLabelSize, "%s %.*s###card", IconOfClass(meta), typeLength, meta.typeName.data());
                return;
            }
            const int instanceLength = static_cast<int>(eastl::min(instance.size(), kShownInstanceLength));
            snprintf(label, kHeaderLabelSize, "%s %.*s (%.*s)###card", IconOfClass(meta), typeLength, meta.typeName.data(), instanceLength, instance.data());
        }

        /// The places, among all the components of its node, of the nearest ones of the type of @p component before and after it
        struct Neighbours {
            Optional<size_t> before;
            Optional<size_t> after;
        };

        Neighbours FindNeighbours(const IComponent& component) {
            Neighbours found;
            const SceneNode* const node = component.TryGetNode();
            if (node == nullptr || !component.AllowsSeveral()) {
                return found;
            }
            const StringView type = component.GetTypeMeta().typeName;
            const auto& components = node->GetComponents();
            bool passed = false;
            for (size_t i = 0; i < components.size(); ++i) {
                if (components[i].Get() == &component) {
                    passed = true;
                } else if (components[i]->GetTypeMeta().typeName == type) {
                    if (passed) {
                        found.after = i;
                        break;
                    }
                    found.before = i;
                }
            }
            return found;
        }

        void DrawMoveItems(const IComponent& component, ComponentCardAnswer& answer) {
            const Neighbours neighbours = FindNeighbours(component);
            if (!neighbours.before && !neighbours.after) {
                return;
            }
            if (ImGui::MenuItem(ICON_LC_ARROW_UP " Move up", nullptr, false, neighbours.before.has_value())) {
                answer.moveTo = neighbours.before;
            }
            if (ImGui::MenuItem(ICON_LC_ARROW_DOWN " Move down", nullptr, false, neighbours.after.has_value())) {
                answer.moveTo = neighbours.after;
            }
        }

        /// The key of whether a card is open: what the component is, not the node or the id stack, so the next node that has one shows it the same way
        ImGuiID OpenStateId(const ClassMeta& meta, uint32_t ordinal) {
            return ImHashData(&ordinal, sizeof(ordinal), ImHashStr(meta.typeName.data(), meta.typeName.size()));
        }

        void DrawEnabledBox(IComponent& component, const ComponentCardContext& context, ComponentCardAnswer& answer) {
            bool enabled = component.IsEnabled();
            if (ImGui::Checkbox("##card_enabled", &enabled)) {
                component.SetEnabled(enabled);
                component.OnPropertyWritten(IComponent::kEnabledFieldName);
                context.highlights.Dismiss(context.nodeId, component.GetTypeMeta().typeName, IComponent::kEnabledFieldName, OrdinalOf(component));
                answer.changed = true;
            }
            ItemTooltip(kEnabledTooltip);
        }

        void DrawMenu(IComponent& component, const ComponentCardContext& context, const ComponentApplyOffer& apply, ComponentCardAnswer& answer) {
            if (!ImGui::BeginPopup(kMenuPopup)) {
                return;
            }
            if (ImGui::MenuItem(ICON_LC_ROTATE_CCW " Reset", nullptr, false, CanReset(context.defaults, component))) {
                answer.changed |= context.defaults.ResetAll(component);
                context.highlights.DismissComponent(context.nodeId, component.GetTypeMeta().typeName, OrdinalOf(component));
            }
            if (ImGui::MenuItem(ICON_LC_COPY " Copy")) {
                CopyToClipboard(component);
            }
            if (apply.shown) {
                if (ImGui::MenuItem(ICON_LC_UPLOAD " Apply to prefab##card_apply_prefab", nullptr, false, apply.enabled)) {
                    answer.applyToPrefab = true;
                }
                if (!apply.enabled) {
                    ItemTooltip(kApplyDisabledTooltip);
                }
            }
            DrawMoveItems(component, answer);
            if (ImGui::MenuItem(ICON_LC_TRASH_2 " Remove")) {
                answer.remove = true;
            }
            ImGui::EndPopup();
        }

    }  // namespace

    ComponentCardAnswer DrawComponentCard(int index, IComponent& component, const ComponentCardContext& context, const ComponentApplyOffer& apply, FunctionRef<bool()> body) {
        ComponentCardAnswer answer;
        const ClassMeta& meta = component.GetTypeMeta();
        ImGui::PushID(index);
        ImGui::SetCursorPosY(ImGui::GetCursorPosY() + ImGui::GetFontSize() * kCardGapInFontSizes);

        char label[kHeaderLabelSize];
        FormatHeaderLabel(label, component);
        const float right = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;
        const bool dimmed = !component.IsEnabled();
        if (dimmed) {
            ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyle().Colors[ImGuiCol_TextDisabled]);
        }
        // Where ImGui starts the label of a framed tree node: after the arrow and three paddings
        const float labelLeft = ImGui::GetCursorScreenPos().x + ImGui::GetTreeNodeToLabelSpacing() + ImGui::GetStyle().FramePadding.x;
        const uint32_t ordinal = OrdinalOf(component);
        ImGui::SetNextItemStorageID(OpenStateId(meta, ordinal));
        // The checkbox and the menu button lie over the header, which must let them take the pointer
        const bool open = SectionHeader(label, ImGuiTreeNodeFlags_AllowOverlap);
        if (dimmed) {
            ImGui::PopStyleColor();
        }
        const ImVec2 headerMin = ImGui::GetItemRectMin();
        FillItemWithTouchFlash(context.highlights.ComponentAlpha(context.nodeId, meta.typeName, ordinal));
        if (!dimmed) {
            TintHeaderIcon(meta, labelLeft);
        }

        const float menuLeft = right - ImGui::GetFrameHeight();
        if (component.CanBeDisabled()) {
            ImGui::SameLine();
            ImGui::SetCursorScreenPos({menuLeft - ImGui::GetStyle().ItemInnerSpacing.x - ImGui::GetFrameHeight(), headerMin.y});
            DrawEnabledBox(component, context, answer);
        }
        ImGui::SameLine();
        ImGui::SetCursorScreenPos({menuLeft, headerMin.y});
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
        if (IconButton(ICON_LC_ELLIPSIS_VERTICAL, "Component actions", "card_menu")) {
            ImGui::OpenPopup(kMenuPopup);
        }
        ImGui::PopStyleColor();
        // Before the body, so the fields of this frame show what the menu did
        DrawMenu(component, context, apply, answer);

        if (open) {
            ImGui::Indent();
            answer.changed |= body();
            ImGui::Unindent();
        }

        ImGui::PopID();
        return answer;
    }

}  // namespace BECore
