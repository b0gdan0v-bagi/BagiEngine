#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/FunctionRef.h>
#include <Widgets/FieldDrawers/FieldDrawers.h>
#include <cstddef>
#include <imgui.h>

namespace BECore {

    // What the pickers of the editor are made of; what every picker does is the contract of AssetPicker.h

    inline constexpr StringView kPickerNoneText = "(none)";
    /// The ImGui id of the "(none)" row of a list
    inline constexpr const char* kPickerNoneId = "##picker_none";
    inline constexpr size_t kPickerSearchSize = 128;

    /// The button, its tooltip and its popup. @p onOpen runs at the click that opens the popup; @p drawContent draws what is in the popup, whose id it
    /// gets, and answers the clicked value
    [[nodiscard]] Optional<PoolString> DrawPickerButton(const char* id, const char* icon, StringView current, FunctionRef<void()> drawTooltip, FunctionRef<void()> onOpen,
                                                        FunctionRef<Optional<PoolString>(ImGuiID popup)> drawContent);

    /// The search box at the top of a popup, @p reserved pixels short of the list's width, with the keyboard as the popup appears; @return whether the
    /// text changed
    bool DrawPickerSearch(char (&text)[kPickerSearchSize], float reserved);

    /// The scrolled list under the search box; `ImGui::EndChild` follows whatever it answers
    [[nodiscard]] bool BeginPickerList();

    /**
     * @brief What a drawer of a name draws: @p pick (not called without @p withPicker, as in a `readonly` field) and the name @p current as free text
     * behind it, since the thing named may not exist yet
     *
     * @p value is the address of the value that holds the name and @p pick gets the id of its button. @return the new name: a picked one at once, a typed
     * one when it is committed (InputCommittedText)
     */
    [[nodiscard]] Optional<PoolString> DrawPickedNameField(const FieldDrawerContext& context, const void* value, StringView current, bool withPicker,
                                                           FunctionRef<Optional<PoolString>(const char* id)> pick);

}  // namespace BECore
