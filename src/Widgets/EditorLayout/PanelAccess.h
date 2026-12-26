#pragma once

#include <BECore/Types/Types.h>
#include <Widgets/PanelAssets/PanelControl.h>

namespace BECore {

    /**
     * @brief Why an agent may not read or write a panel at all, or nothing when it may
     *
     * A panel is refused when its own open command is refused by `FindAgentRefusal` (derived: a panel added under `agentChat.` or `project.` is denied with no
     * change here) or when its config name is in the engine's own table (a panel with no open command, a host of dialogs, is only found there). The answer is one
     * sentence for the agent. A panel that is refused is neither listed nor read nor written (`.claude/rules/control-editor-api.md`, "What an agent may run").
     */
    [[nodiscard]] Optional<StringView> FindPanelRefusal(const IPanelControl& panel);

    /**
     * @brief Why an agent may not read or write one binding of an open panel, or nothing when it may
     *
     * @p bind is the text the asset uses (`prefs.externalEditor`). The rule is a denylist like the command table's: matched by text, an entry ending in a dot by
     * prefix, so a binding added later is allowed until someone lists it. A field of the border of `FindAgentRefusal` belongs here in the commit that adds it
     * (one that names any program to run is the terminal by another door, one that picks a paid provider spends the person's money), and so does one that edits
     * the scene outside an edit group. A path field does not.
     */
    [[nodiscard]] Optional<StringView> FindBindingRefusal(StringView panelId, StringView bind);

    /// A panel of the engine an agent may not use, by the config name of its asset
    struct PanelDenial {
        StringView panel;
        StringView reason;
    };

    /// One binding of a panel an agent may not read or write
    struct BindingDenial {
        StringView panel;
        StringView bind;
        StringView reason;
    };

    /// The tables, for a test that no entry is dead
    [[nodiscard]] Span<const PanelDenial> GetPanelDenials();
    [[nodiscard]] Span<const BindingDenial> GetBindingDenials();

}  // namespace BECore
