#pragma once

#include <BECore/Control/JsonWriter.h>
#include <BECore/Types/Types.h>
#include <BECore/Widgets/PanelAssets/PanelControlSurface.h>
#include <Widgets/PanelAssets/PanelControl.h>
#include <cstddef>
#include <cstdint>

namespace BECore {

    class ControlService;

    namespace PanelRootControlErrors {
        /// The id is no panel of this editor: `editor_panels {}` lists the ones an agent may use
        inline constexpr StringView kUnknownPanel = "unknown_panel";
        /// The access list refuses the panel or the binding (`PanelAccess.h`); the message is the reason
        inline constexpr StringView kPanelDenied = "panel_denied";
        /// `editor_panel_set`: the panel is not open, so a person could not edit its field; the message names the command that opens it
        inline constexpr StringView kPanelClosed = "panel_closed";
        /// The panel's asset names no such binding (a refused one is `panel_denied`)
        inline constexpr StringView kUnknownBinding = "unknown_binding";
        /// `editor_panel_set`: the binding is a read-out, a table or a state: it is read with `editor_panels`
        inline constexpr StringView kNotEditable = "not_editable";
        /// `editor_panel_set`: the control's `enableWhen` reads false now
        inline constexpr StringView kControlDisabled = "control_disabled";
        /// `editor_panel_set`: the control's `visible` (or a popup above it) reads false now
        inline constexpr StringView kControlHidden = "control_hidden";
        /// `editor_panel_set`: the value does not fit the control
        inline constexpr StringView kBadValue = "bad_value";
    }  // namespace PanelRootControlErrors

    /**
     * The frames a `since` call waits for the version to move. A waiting call holds back every request behind it (`Control/CLAUDE.md`, "Frame and threads"), so this stays
     * small; a wait that lasts belongs to the jobs of `editor-mcp-jobs`
     */
    inline constexpr uint32_t kMaxPanelWaitFrames = 30;

    /// The most bytes of a text value an answer of a whole panel carries; a longer one is cut and says `clipped`
    inline constexpr size_t kMaxPanelTextBytes = 200;
    /// The most choices of a control, read-outs and states a whole panel's answer lists; the answer says `truncated` when it cut
    inline constexpr size_t kMaxPanelChoices = 32;
    inline constexpr size_t kMaxPanelReadouts = 40;
    /// The most bytes of one binding read with `{id, bind}`
    inline constexpr size_t kMaxPanelBindingBytes = 4096;

    /**
     * @brief The controls, read-outs, tables and states of @p panel that an agent may read and write, in tree order
     *
     * Empty for a panel `FindPanelRefusal` refuses, with no asset, and with every binding `FindBindingRefusal` refuses left out. A binding the asset names twice is
     * one entry: the control wins over a read-out, a read-out over a state. `editor_panels` and the `inputs` of `editor_commands` both read it, so they never differ.
     */
    [[nodiscard]] Vector<PanelControlInfo> CollectAgentControls(const IPanelControl& panel);

    /**
     * @brief Writes `[{bind, value}]` for the @p binds of @p panel that `CollectAgentControls` names, in the order given, as `editor_panels {id, bind}` reads them
     *
     * A bind the asset does not name, or the access list refuses, is left out, so a caller's list can never reach a binding an agent may not read. A text is cut at
     * `kMaxPanelTextBytes`; a table is `null`.
     */
    void WriteBindValues(JsonWriter& writer, const IPanelControl& panel, Span<const StringView> binds);

    /// Whether an agent sets the control: a text, a check box, a number or a choice, not a read-out, a table or a state
    [[nodiscard]] bool IsSettable(const PanelControlInfo& info);

    /// `text`, `bool`, `number`, `choice`, `table`, `readout` or `state`: the `kind` of an answer
    [[nodiscard]] StringView PanelKindName(PanelControlKind kind);

    /// The start of @p text, at most @p maxBytes long, never cutting a UTF-8 character in two
    [[nodiscard]] StringView ClipAtCharacter(StringView text, size_t maxBytes);

    /**
     * @brief Registers `editor_panels` and `editor_panel_set` on @p service (`.claude/rules/control-editor-api.md`)
     *
     * They reach the models of the panels the asset names and nothing else: no root of `ControlRoots`, so `get_property` and `set_property` never touch a panel's model.
     * A panel and a binding the access list refuses are neither read nor written. `UnregisterPanelRootControl` ends the registration.
     */
    void RegisterPanelRootControl(ControlService& service);

    void UnregisterPanelRootControl(ControlService& service);

}  // namespace BECore
