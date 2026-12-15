#pragma once

namespace BECore {

    class ControlService;
    class FieldHelp;

    /**
     * @brief Gives `describe_type` of @p service the field help of @p help (`.claude/rules/control-editor-api.md` and `Reflection/CLAUDE.md`, "Reflection methods")
     *
     * Only the text of the two help files is offered: the `tooltip` attribute of a field is `attributes.tooltip` of the same answer already. @p help must outlive the registration,
     * which its owner ends with `UnregisterFieldHelpControl`.
     */
    void RegisterFieldHelpControl(ControlService& service, const FieldHelp& help);

    void UnregisterFieldHelpControl(ControlService& service);

}  // namespace BECore
