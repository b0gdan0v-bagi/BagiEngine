#pragma once

#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <cstdint>

namespace BECore {

    /// What a command's argument is made of. `Number` is a finite real; `Integer` a whole number from 0 to 2^53 (an index or an id, which a fraction or an exponent form would
    /// miss)
    CORE_ENUM(EditorArgumentKind, uint8_t, Text, Number, Integer, Literal)

    /// The argument of a row of the command table that takes one (the doc comment of its id in EditorCommands.h says the same in prose)
    struct EditorCommandArgument {
        EditorArgumentKind kind = EditorArgumentKind::Text;
        /// False: the row runs without one; every row in the list needs its argument, a row with none does nothing
        bool required = true;
        StringView meaning;
        /// The only texts a Literal argument accepts (any other does nothing); empty for the other kinds
        Span<const StringView> values;
    };

    /// What a row that ends the editor does: an agent's connection goes down with it, but for Play, where the program and its servers stay and the panels go
    CORE_ENUM(EditorEnding, uint8_t, Quit, Restart, Play)

    /// A row of the table whose command ends or replaces the editor. `editor_command` refuses it over unsaved edits, unless told to drop them, and its
    /// answer says what ends and how to reach an editor again, when the command did ask for that
    struct EditorEndingRow {
        StringView id;
        /// The argument the row ends the editor with; empty: whatever it takes (`project.new.create` with `only` ends nothing)
        StringView argument;
        EditorEnding ending = EditorEnding::Quit;
        /// One sentence for the agent: what ends with the editor
        StringView closing;
        /// The panel that says why the row ended nothing, when it is not the row's own: the answer names it then
        StringView failurePanel{};
    };

    /// The ending row @p id runs as with @p argument (empty for none), or nullptr
    [[nodiscard]] const EditorEndingRow* FindEndingRow(StringView id, StringView argument);

    /// The group of a row: the text of its id before the first dot (`view.poolStrings` is `view`); a game's `<prefix>.<name>` rows follow the same rule.
    /// A view into @p id
    [[nodiscard]] StringView GetCommandGroup(StringView id);

    /**
     * @brief Why an agent may not run the command @p id, or nothing when it may.
     *
     * The rule is a denylist matched by id or, for an entry ending in a dot, by prefix: a row added later is allowed until someone moves it, and a row added
     * under a denied prefix is denied with no change here. A row is listed only for the border between an agent and the person: signing in to accounts, issuing
     * and revoking tokens, the terminal, the program's update of itself. It is not listed because it starts a program or needs a dialog (a dialog row takes its
     * path as an argument). `.claude/rules/control-editor-api.md`, "What an agent may run". The answer is one sentence for the agent.
     */
    [[nodiscard]] Optional<StringView> FindAgentRefusal(StringView id);

    /// The argument of the row @p id, of the table or a command of a document kind, or nullptr for a row that takes none (or no such row). A panel field a row reads (`stringTable.addKey` takes its
    /// name from the panel's field) is not an argument
    [[nodiscard]] const EditorCommandArgument* FindCommandArgument(StringView id);

    /// One line of the denylist: an id, or with a trailing dot every id that starts so
    struct AgentDenial {
        StringView entry;
        StringView reason;
    };

    /// The denylist, for a test that no entry is dead
    [[nodiscard]] Span<const AgentDenial> GetAgentDenials();

    struct EditorArgumentRow {
        StringView id;
        EditorCommandArgument argument;
    };

    /// Every row that takes an argument, in no order
    [[nodiscard]] Span<const EditorArgumentRow> GetCommandArguments();

    /// A row whose effect comes later than the frame it ran in (a build, a generation): `editor_command` answers `started` and the values of @ref watch, bindings of the
    /// panel that owns the row's button, which show how far it is
    struct EditorLongRow {
        StringView id;
        /// The argument the row is long for; empty: whatever it takes (`artgen.run` with `cancel` is short)
        StringView argument;
        Span<const StringView> watch;
        /// The job kind (`ControlJobs`) whose operation the row starts: `editor_command` answers `job` when it did. Empty: the row ends in one frame or is no job
        StringView jobKind;
    };

    /// The long row @p id runs as with @p argument (empty for none), or nullptr
    [[nodiscard]] const EditorLongRow* FindLongCommand(StringView id, StringView argument);

    /// Every long row, for a test that each watched binding is named by its panel's asset
    [[nodiscard]] Span<const EditorLongRow> GetLongCommands();

}  // namespace BECore
