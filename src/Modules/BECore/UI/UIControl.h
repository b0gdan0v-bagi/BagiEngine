#pragma once

#include <BECore/Types/Types.h>

namespace BECore {

    class ControlService;

    /// Error codes of `ui_tree`, `ui_click` and `ui_type` (the protocol part that is not shared with other methods; the common ones are in ControlErrors)
    namespace UIControlErrors {
        inline constexpr StringView kNoScene = "no_scene";
        inline constexpr StringView kNotFound = "not_found";
        inline constexpr StringView kNotClickable = "not_clickable";
        inline constexpr StringView kNotTextField = "not_text_field";
        inline constexpr StringView kNoFocus = "no_focus";
    }  // namespace UIControlErrors

    /**
     * @brief Registers `ui_tree`, `ui_click`, `ui_type` and `ui_back`: the in-game UI of the active scene looked at, pressed and typed into as a person would.
     *
     * Shapes, behaviour and error codes: `.claude/rules/ui-control-api.md`. The documents of `RmlUiDocumentComponent` have a DOM of their own and are not seen.
     * Registering twice replaces the handlers.
     */
    void RegisterUIControl(ControlService& service);

}  // namespace BECore
