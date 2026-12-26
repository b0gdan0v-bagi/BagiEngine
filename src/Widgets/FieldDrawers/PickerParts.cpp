#include "PickerParts.h"

#include <Widgets/EditorLayout/EditorControls.h>
#include <Widgets/FieldDrawers/AssetPicker.h>
#include <Widgets/ImGuiTextInput.h>
#include <cstdio>

namespace BECore {

    namespace {

        constexpr const char* kPopupId = "##picker";

        // Sizes in em, so a picker follows the font scale
        constexpr float kListWidthEm = 30.0f;
        constexpr float kListHeightEm = 20.0f;
        constexpr size_t kLabelSize = 128;

    }  // namespace

    Optional<PoolString> DrawPickerButton(const char* id, const char* icon, StringView current, FunctionRef<void()> drawTooltip, FunctionRef<void()> onOpen,
                                          FunctionRef<Optional<PoolString>(ImGuiID popup)> drawContent) {
        ImGui::PushID(id);
        const ImGuiID popup = ImGui::GetID(kPopupId);
        ImGui::PopID();
        const bool clicked = IconButton(icon, nullptr, id);
        const bool disabled = (ImGui::GetItemFlags() & ImGuiItemFlags_Disabled) != 0;
        // Appended to, not set: whoever draws the field may add a text of its own to the same tooltip
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip | ImGuiHoveredFlags_AllowWhenDisabled) && ImGui::BeginTooltip()) {
            drawTooltip();
            ImGui::EndTooltip();
        }

        Optional<PoolString> picked;
        ImGui::PushID(id);
        if (clicked) {
            onOpen();
            ImGui::OpenPopup(kPopupId);
        }
        if (ImGui::BeginPopup(kPopupId)) {
            if (disabled) {
                ImGui::CloseCurrentPopup();
            } else if (const Optional<PoolString> chosen = drawContent(popup)) {
                if (chosen->ToStringView() != current) {
                    picked = chosen;
                }
                ImGui::CloseCurrentPopup();
            }
            ImGui::EndPopup();
        }
        ImGui::PopID();
        return picked;
    }

    bool DrawPickerSearch(char (&text)[kPickerSearchSize], float reserved) {
        if (ImGui::IsWindowAppearing()) {
            ImGui::SetKeyboardFocusHere();
        }
        ImGui::SetNextItemWidth(ImGui::GetFontSize() * kListWidthEm - reserved);
        return ImGui::InputTextWithHint("##picker_search", "Search", text, sizeof(text));
    }

    bool BeginPickerList() {
        const float em = ImGui::GetFontSize();
        return ImGui::BeginChild("##picker_list", ImVec2(em * kListWidthEm, em * kListHeightEm), ImGuiChildFlags_Borders | ImGuiChildFlags_AlwaysUseWindowPadding);
    }

    Optional<PoolString> DrawPickedNameField(const FieldDrawerContext& context, const void* value, StringView current, bool withPicker, FunctionRef<Optional<PoolString>(const char* id)> pick) {
        Optional<PoolString> name;
        if (withPicker) {
            char id[kLabelSize];
            WritePickerButtonId(id, context.name, context.id);
            const float width = ImGui::CalcItemWidth();
            name = pick(id);
            ContinueFieldAfterPicker(width);
        }
        char label[kLabelSize];
        WriteFieldLabel(label, context);
        const StringView shown = name ? name->ToStringView() : current;
        if (const Optional<StringView> typed = InputCommittedText(label, value, shown)) {
            name = PoolString::Intern(*typed);
        }
        return name;
    }

}  // namespace BECore
