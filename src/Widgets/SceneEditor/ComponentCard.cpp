#include "ComponentCard.h"

#include <BECore/Clipboard/Clipboard.h>
#include <BECore/Config/StringXmlWriter.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Scene/IComponent.h>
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

namespace BECore {

    namespace {

        constexpr size_t kHeaderLabelSize = 128;
        /// The room above a card besides the item spacing, in font sizes: with no frame around a card the gap is what parts it from the one before
        constexpr float kCardGapInFontSizes = 0.4f;
        constexpr const char* kMenuPopup = "##card_actions";
        constexpr const char* kEnabledTooltip = "Component enabled";
        /// The serialized name of the flag the checkbox writes: what OnPropertyWritten() and the touch marks know it by
        constexpr StringView kEnabledField = "enabled";
        constexpr StringView kCopiedText = "Component copied";
        constexpr const char* kApplyDisabledTooltip = "No field of this component was edited here; a row of the Prefab overrides section applies one written by code";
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

        void DrawEnabledBox(IComponent& component, const ComponentCardContext& context, ComponentCardAnswer& answer) {
            bool enabled = component.IsEnabled();
            if (ImGui::Checkbox("##card_enabled", &enabled)) {
                component.SetEnabled(enabled);
                component.OnPropertyWritten(kEnabledField);
                context.highlights.Dismiss(context.nodeId, component.GetTypeMeta().typeName, kEnabledField);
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
                context.highlights.DismissComponent(context.nodeId, component.GetTypeMeta().typeName);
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
        snprintf(label, sizeof(label), "%s %.*s##card", IconOfClass(meta), static_cast<int>(meta.typeName.size()), meta.typeName.data());
        const float right = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;
        const bool dimmed = !component.IsEnabled();
        if (dimmed) {
            ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyle().Colors[ImGuiCol_TextDisabled]);
        }
        // Where ImGui starts the label of a framed tree node: after the arrow and three paddings
        const float labelLeft = ImGui::GetCursorScreenPos().x + ImGui::GetTreeNodeToLabelSpacing() + ImGui::GetStyle().FramePadding.x;
        // The checkbox and the menu button lie over the header, which must let them take the pointer
        const bool open = SectionHeader(label, ImGuiTreeNodeFlags_AllowOverlap);
        if (dimmed) {
            ImGui::PopStyleColor();
        }
        const ImVec2 headerMin = ImGui::GetItemRectMin();
        FillItemWithTouchFlash(context.highlights.ComponentAlpha(context.nodeId, meta.typeName));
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
