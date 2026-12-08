#pragma once

#include <cstddef>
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
        // ImGui writes the typed text back once more after a field loses the focus, and for a resizable one whose state another text field took over it
        // reads a null pointer. The active frames wrote that text already, so the write is dropped
        ImGuiContext& context = *ImGui::GetCurrentContext();
        const ImGuiID id = ImGui::GetID(label);
        if (context.InputTextDeactivatedState.ID == id && context.InputTextState.ID != id) {
            context.InputTextDeactivatedState.ID = 0;
        }
        return ImGui::InputText(label, text.data(), text.capacity() + 1, flags | ImGuiInputTextFlags_CallbackResize, &Detail::ResizeInputText<TString>, &text);
    }

}  // namespace BECore
