#pragma once

#include <BECore/Types/Types.h>
#include <cstddef>
#include <cstdint>
#include <imgui.h>
#include <imgui_internal.h>

namespace BECore {

    namespace Detail {

        template <typename TString>
        int ResizeInputText(ImGuiInputTextCallbackData* data) {
            if (data->EventFlag == ImGuiInputTextFlags_CallbackResize) {
                TString& text = *static_cast<TString*>(data->UserData);
                text.resize(static_cast<size_t>(data->BufTextLen));
                data->Buf = text.data();
            }
            return 0;
        }

    }  // namespace Detail

    /**
     * @brief `ImGui::InputText` over a string (`String`, `ArenaString`) that grows with what is typed, so no value is cut
     *
     * ImGui keeps the typed text of an active field itself and copies it into @p text, so a caller may fill the string with the current value before each
     * call. @p flags must not hold a callback flag.
     */
    template <typename TString>
    bool InputGrowingText(const char* label, TString& text, ImGuiInputTextFlags flags = ImGuiInputTextFlags_None) {
        // ImGui writes the typed text back once more after a field loses the focus. For a resizable one whose state another text field took over,
        // the CallbackResize branch that follows the write (imgui_widgets.cpp) reads `state->ID` while `state` is null. The active frames wrote that
        // text already, so the write is dropped. The guard goes once ImGui checks `state` there
        ImGuiContext& context = *ImGui::GetCurrentContext();
        const ImGuiID id = ImGui::GetID(label);
        if (context.InputTextDeactivatedState.ID == id && context.InputTextState.ID != id) {
            context.InputTextDeactivatedState.ID = 0;
        }
        return ImGui::InputText(label, text.data(), text.capacity() + 1, flags | ImGuiInputTextFlags_CallbackResize, &Detail::ResizeInputText<TString>, &text);
    }

    /**
     * @brief A text field whose typing reaches its value only when it is committed: Enter, or leaving the field with another text
     *
     * For a value that must not take every key (a name that is interned). @p owner is the address of that value and @p current its text now. What is
     * typed is kept here and dropped, never committed, when the field of this ImGui id is not that value any more (another owner or another text) or was
     * not drawn in the frame before. The field is the last item afterwards. Main thread only.
     *
     * @return the committed text, which differs from @p current; valid until the next call
     */
    [[nodiscard]] Optional<StringView> InputCommittedText(const char* label, const void* owner, StringView current);

    /// How many texts InputCommittedText has committed. A field may be left while another item is already held, so whoever records undo steps compares
    /// the count around its draw and ends the step of a commit there
    [[nodiscard]] uint64_t GetTextCommitCount();

}  // namespace BECore
