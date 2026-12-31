#pragma once

#include <BECore/Memory/ArenaAllocator.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Reflection/TextView.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/MoveOnlyFunction.h>
#include <Widgets/EditorLayout/EditorCommandAccess.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <cstdint>

namespace BECore {

    class ControlService;

    namespace EditorCommandControlErrors {
        /// `editor_command` / `editor_commands`: the id is no row of the table
        inline constexpr StringView kUnknownCommand = "unknown_command";
        /// `editor_command`: the access list refuses an agent this row; the message is the reason
        inline constexpr StringView kCommandDenied = "command_denied";
        /// `editor_command`: this editor's host does not offer the row (`EditorHost.h`)
        inline constexpr StringView kCommandUnavailable = "command_unavailable";
        /// `editor_command`: the row ends the editor and there are unsaved edits; the message lists their ids
        inline constexpr StringView kUnsavedChanges = "unsaved_changes";
        /// `editor_command`: the row is a button of a panel that is closed, which would not hear it; the message names the command that opens it
        inline constexpr StringView kPanelClosed = "panel_closed";
        /// `editor_command`: `document.open` opened nothing; the message is the sentence of the refusal and the kinds there are
        inline constexpr StringView kOpenFailed = "open_failed";
    }  // namespace EditorCommandControlErrors

    /// The most rows a listing of `editor_commands` carries; a longer one says `truncated`
    inline constexpr size_t kMaxCommandRows = 50;
    /// The most controls of a panel an `editor_commands {id}` answer names, and the most bytes of the tooltip of each
    inline constexpr size_t kMaxCommandInputs = 8;
    inline constexpr size_t kMaxInputHelpBytes = 160;
    /// The most bytes of the sentence and the most document kinds an `open_failed` message carries
    inline constexpr size_t kMaxOpenSentenceBytes = 200;
    inline constexpr size_t kMaxOpenKinds = 16;

    // The answers of `editor_commands` and `editor_command`. Their texts are views into the table, the pool and the locals of the handler while the answer is written

    struct EditorCommandGroupAnswer {
        BE_CLASS(EditorCommandGroupAnswer)

        BE_REFLECT_FIELD uint64_t count = 0;
        BE_REFLECT_FIELD TextView group;
    };

    /// `editor_commands` with no argument
    struct EditorCommandGroupsAnswer {
        BE_CLASS(EditorCommandGroupsAnswer)

        BE_REFLECT_FIELD ArenaVector<EditorCommandGroupAnswer> groups;
        BE_REFLECT_FIELD uint64_t total = 0;
    };

    struct EditorCommandRowAnswer {
        BE_CLASS(EditorCommandRowAnswer)

        BE_REFLECT_FIELD TextView id;
        BE_REFLECT_FIELD TextView label;
    };

    /// `editor_commands` with a group or a query
    struct EditorCommandRowsAnswer {
        BE_CLASS(EditorCommandRowsAnswer)

        BE_REFLECT_FIELD ArenaVector<EditorCommandRowAnswer> rows;
        /// Present (true) when more rows matched than `kMaxCommandRows`
        BE_REFLECT_FIELD Optional<bool> truncated;
    };

    struct EditorCommandArgumentAnswer {
        BE_CLASS(EditorCommandArgumentAnswer)

        BE_REFLECT_FIELD EditorArgumentKind kind = EditorArgumentKind::Text;
        BE_REFLECT_FIELD TextView meaning;
        BE_REFLECT_FIELD bool required = true;
        /// The only texts a Literal argument accepts; empty for the other kinds
        BE_REFLECT_FIELD ArenaVector<TextView> values;
    };

    /// The panel a row belongs to: the one it opens, or the one that owns it as a button
    struct EditorCommandPanelAnswer {
        BE_CLASS(EditorCommandPanelAnswer)

        BE_REFLECT_FIELD TextView id;
        BE_REFLECT_FIELD bool open = false;
        BE_REFLECT_FIELD TextView openCommand;
        BE_REFLECT_FIELD TextView title;
    };

    /// One control of the panel a row belongs to: what `editor_panel_set` takes as `bind`, with the element's tooltip and its kind (`editor_panels {id}` has the state)
    struct EditorCommandInputAnswer {
        BE_CLASS(EditorCommandInputAnswer)

        BE_REFLECT_FIELD TextView bind;
        BE_REFLECT_FIELD Optional<TextView> help;
        BE_REFLECT_FIELD TextView kind;
    };

    /// `editor_commands` with an id
    struct EditorCommandInfoAnswer {
        BE_CLASS(EditorCommandInfoAnswer)

        BE_REFLECT_FIELD Optional<EditorCommandArgumentAnswer> argument;
        /// The editor's host offers the row (`IsEditorCommandAvailable`)
        BE_REFLECT_FIELD bool available = false;
        /// The default chord; the person may have rebound it
        BE_REFLECT_FIELD Optional<TextView> chord;
        /// Why an agent may not run it
        BE_REFLECT_FIELD Optional<TextView> denied;
        /// Available, not denied, and no closed panel owns it
        BE_REFLECT_FIELD bool enabled = false;
        BE_REFLECT_FIELD TextView group;
        BE_REFLECT_FIELD TextView id;
        /// The controls to set before running the row: those that name it as their Enter or release command first, at most `kMaxCommandInputs`; absent for a row with no
        /// panel, a panel an agent may not use and a panel with no control
        BE_REFLECT_FIELD Optional<ArenaVector<EditorCommandInputAnswer>> inputs;
        BE_REFLECT_FIELD TextView label;
        BE_REFLECT_FIELD Optional<EditorCommandPanelAnswer> panel;
        /// Why the host does not offer the row and what to do instead (`FindEditorCommandUnavailableReason`); absent when it does
        BE_REFLECT_FIELD Optional<TextView> unavailable;
        /// The bindings of the panel that show how far a long row has come (`EditorLongRow`), `editor_panels {id, bind}` reads them; present for a row that is long for some
        /// argument, absent for any other
        BE_REFLECT_FIELD Optional<ArenaVector<TextView>> watch;
    };

    /// The panel as `editor_command` found it after the frame the command ran in
    struct EditorCommandRanPanelAnswer {
        BE_CLASS(EditorCommandRanPanelAnswer)

        BE_REFLECT_FIELD TextView id;
        BE_REFLECT_FIELD bool open = false;
        BE_REFLECT_FIELD TextView title;
    };

    /// `editor_command`: `ran` means the command was emitted, not that it did anything; the effect is read from the state tools. A long row (`EditorLongRow`) answers
    /// the same members and `started: true` and `watch: [{bind, value}]` as well, written by hand in `HandleRun` (the values are typed, so no reflected member holds them)
    struct EditorCommandRanAnswer {
        BE_CLASS(EditorCommandRanAnswer)

        BE_REFLECT_FIELD Optional<TextView> argument;
        /// Of an ending row that asked to end the editor: what ends with it, and how to reach one again (@ref reconnect)
        BE_REFLECT_FIELD Optional<TextView> closing;
        BE_REFLECT_FIELD TextView command;
        /// The job of the operation this command started: a long row's or a document command's (`AppDocumentCommand::job`)
        BE_REFLECT_FIELD Optional<TextView> job;
        BE_REFLECT_FIELD Optional<EditorCommandRanPanelAnswer> panel;
        BE_REFLECT_FIELD bool ran = true;
        BE_REFLECT_FIELD Optional<TextView> reconnect;
    };

    /// The rows of the command table and of the active game, read at each call
    using EditorCommandProvider = MoveOnlyFunction<Span<const EditorCommand>()>;

    /// The ids of the documents with unsaved edits, collected when a row would end the editor
    using EditorUnsavedProvider = MoveOnlyFunction<Vector<String>()>;

    /// Whether the editor has drawn its first frame, which sets its panels; empty: from the start
    using EditorReadyProvider = MoveOnlyFunction<bool()>;

    /**
     * @brief Registers `editor_commands` and `editor_command` on @p service (`.claude/rules/control-editor-api.md`)
     *
     * They are the agent's door to the command table: a row the access list denies (`EditorCommandAccess.h`) is not listed and not run. @p provider is called on the
     * main thread at each call, so a row the game registers later shows with no change here. An `editor_command` waits while @p ready says no,
     * and answers `not_editor`, asking none of the providers again, when the registration ends while it waits.
     * While an edit group of the engine's scene history is open, a row is refused with `edit_open` by its `EditorCommand::sceneGroup`.
     * `UnregisterEditorCommandControl` ends the registration.
     */
    void RegisterEditorCommandControl(ControlService& service, EditorCommandProvider provider, EditorUnsavedProvider unsaved, EditorReadyProvider ready = {});

    /// Ends the registration and leaves an `editor_command` that runs `mode.toggle` alone (any other id is `not_editor`): the widget that answers the commands dies
    /// at a switch to the Play run mode, and this is an agent's way back
    void UnregisterEditorCommandControl(ControlService& service);

}  // namespace BECore
