#pragma once

#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <BECore/Utils/FunctionRef.h>
#include <cstddef>
#include <cstdint>

namespace BECore {

    /// The side of a command to bring what it names to: an undo applies `Before`, a redo `After`
    CORE_ENUM(EditSide, uint8_t, Before, After)

    /// What a call of CommandHistory that applies steps did
    CORE_ENUM(EditResult, uint8_t, NothingToDo, Applied, StepDropped)

    /// What a command does to what it names
    CORE_ENUM(EditAction, uint8_t, Write, Add, Remove, Move)

    /// The author of an edit the editor's own UI made, as EditStep::author names one
    inline constexpr StringView kEditorAuthor = "editor";

    /// Whether @p author, as EditStep::author names one, is a program and not the person: not empty, and not the editor's UI, its Console or a replay
    [[nodiscard]] bool IsAgentAuthor(StringView author);

    /// The bytes a value takes in a description of an edit: a step may hold a whole list or a long text
    inline constexpr size_t kMaxDescribedValueBytes = 64;

    /// @p text up to @p maxBytes, not cut inside a UTF-8 sequence; @p cut is set when something was left out, else left as it is
    [[nodiscard]] StringView CutDescribedText(StringView text, size_t maxBytes, bool& cut);

    /// What a client's write of a document named, kept on its step for a list of changes: the commands of a document's step hold whole forms and
    /// describe nothing
    struct DocumentWrite {
        EditAction action = EditAction::Write;
        String address;  ///< what was written, as a person reads it; client text
        String before;   ///< of a write of one value: what it held, cut to kMaxDescribedValueBytes
        String after;    ///< and what it holds since
        bool hasValues = false;
        bool cut = false;  ///< `before` or `after` lack a part, so equal texts do not say an equal value
    };

    /// What a command tells a reader about itself (a control client's `history`, the editor's list of changes); nothing here is used to apply it
    struct EditDescription {
        /// One field, as the text its file form holds on either side
        struct Change {
            String path;
            StringView before;
            StringView after;
        };

        EditAction action = EditAction::Write;
        /// `SceneNode::GetRuntimeId()` of the node the command acts on; 0 for none
        uint64_t node = 0;
        /// The class name of the component, static storage; empty for none
        StringView component;
        /// The place of that component among all components of its node, at the time of the edit
        size_t componentPlace = 0;
        /// Of a Move of a component: the place it had
        size_t componentFrom = 0;
        /// Of a Remove of a node: the runtime ids of the nodes that left with it
        Vector<uint64_t> below;
        /// The name of the node an Add or a Remove of a node is about, which may be in no tree any more; static storage
        StringView name;
        /// The views look at the command and are good until it changes or describes itself again. An Add or a Remove of a list element names the element
        /// as a change with no sides
        Vector<Change> changes;
    };

    /**
     * @brief One change inside a step of a CommandHistory: what it takes to bring one thing to either side
     *
     * A command is data. It names what it changes (an id, a path) and never points at it: the object may be gone, or made again, between two calls. The
     * history knows nothing about what a command acts on: its owner derives from this class and applies a command in the function it hands to `Undo`,
     * `Redo` and `JumpTo`, which is where the object acted on comes from.
     */
    class IEditCommand {
    public:
        IEditCommand() = default;
        IEditCommand(const IEditCommand&) = delete;
        IEditCommand& operator=(const IEditCommand&) = delete;
        virtual ~IEditCommand() = default;

        /**
         * @brief Takes @p newer, made right after this command, into this one: `Before` stays and `After` becomes the newer one's
         *
         * False, with nothing changed, when @p newer is about something else (another thing, or a command of another class). The history then keeps both,
         * the newer one applied after the older ones, so commands that can meet in one merged step must not depend on that order.
         */
        [[nodiscard]] virtual bool Absorb(IEditCommand& /*newer*/) {
            return false;
        }

        /// Whether both sides are the same, so that applying either would change nothing
        [[nodiscard]] virtual bool HasNoChange() const {
            return false;
        }

        /// Adds to @p into what this command changes, for a reader; a command that has nothing to say leaves it as it is
        virtual void Describe(EditDescription& /*into*/) const {}
    };

    /// What one undo takes back
    struct EditStep {
        String label;
        /// What the step changes, as a key of its owner's choice: a step with the same non-empty target as the open top step joins it. Empty never merges
        String mergeTarget;
        Vector<UniquePtr<IEditCommand>> commands;
        /// Who made the step, as its owner names them (a control client); empty for none. A step of another author joins nothing
        String author;
        /// Given by the history that takes the step; no two steps of a run of the program share one
        uint64_t serial = 0;
        /// Settled as it is (CommandHistory::MarkKept): nothing joins it, and a revert of an author's work stops at it
        bool kept = false;
        /// An agent's step that holds an edit the person made as well
        bool mixed = false;
        /// The document was saved while the step was an open group, so the file holds it although no saved position says so
        bool savedWhileOpen = false;
        /// Set for a client's write of a document alone
        Optional<DocumentWrite> write;
    };

    /**
     * @brief The steps of an edited document, for undo and redo, with the place where it was saved
     *
     * A position is the number of steps that are applied: 0 is the document before the oldest step held, `GetStepCount()` the newest state. A full history
     * drops its oldest step for a new one, so whoever keeps a place across steps keeps its `GetStepNumber()`. The contract: `CLAUDE.md` of this folder.
     */
    class CommandHistory {
    public:
        static constexpr size_t kMaxSteps = 256;

        /// Brings what a command names to one side; false when it cannot. It must not call the history that runs it
        using ApplyCommand = FunctionRef<bool(IEditCommand&, EditSide)>;

        /**
         * @brief Records a step that is already applied: the history only keeps it
         *
         * Answers the step it did not keep, for an owner to take back what it noted with it, since no undo of it can come: @p step when that changes nothing,
         * the open top step when @p step joined it and brought it back to where it began. Empty otherwise.
         */
        Optional<EditStep> Push(EditStep step);

        /// The open top step takes nothing more: call it where a gesture ends
        void Seal() {
            _isTopOpen = false;
        }

        EditResult Undo(ApplyCommand apply);
        EditResult Redo(ApplyCommand apply);

        /// Undoes or redoes step by step up to @p position. `NothingToDo` for the current one and for one past the last step
        EditResult JumpTo(size_t position, ApplyCommand apply);

        [[nodiscard]] bool CanUndo() const {
            return _position > 0;
        }

        [[nodiscard]] bool CanRedo() const {
            return _position < _steps.size();
        }

        [[nodiscard]] size_t GetStepCount() const {
            return _steps.size();
        }

        [[nodiscard]] size_t GetPosition() const {
            return _position;
        }

        /// The position counted with the steps the cap dropped since the last Clear(): it names the same state whatever fell off
        [[nodiscard]] size_t GetStepNumber() const {
            return _dropped + _position;
        }

        /// The position that has the number @p number; empty when the cap dropped it
        [[nodiscard]] Optional<size_t> FindPositionOf(size_t number) const {
            return number >= _dropped ? Optional<size_t>(number - _dropped) : Optional<size_t>();
        }

        /// The step @p index, the oldest being 0; the reference and its texts live until the history changes
        [[nodiscard]] const EditStep& GetStep(size_t index) const;

        [[nodiscard]] StringView GetLabel(size_t index) const {
            return GetStep(index).label;
        }

        /// Names who made the step @p index, over its author; nothing for an index of no step. Moves the version, so a view that lists authors follows
        void SetStepAuthor(size_t index, String author);

        /// Keeps @p write with the step @p index; nothing for an index of no step. Moves the version
        void SetStepWrite(size_t index, DocumentWrite write);

        /// Sets `kept` of @p count steps from the step @p first, those past the last left out. The flag stays through undo and redo
        void MarkKept(size_t first, size_t count);

        /// The position that is the saved document; empty while none is
        [[nodiscard]] Optional<size_t> GetSavedPosition() const {
            return _savedPosition;
        }

        /// The document at the current position is the saved one
        void MarkSaved();

        /// No position is the saved one until the next `MarkSaved`
        void ForgetSavedPoint();

        [[nodiscard]] bool IsAtSavedPoint() const {
            return _savedPosition == _position;
        }

        /// Drops every step; the document as it is counts as saved, as in a new history
        void Clear();

        /// Moves on every change of the steps, the position or the saved point, so a view is made again only then
        [[nodiscard]] uint64_t Version() const {
            return _version;
        }

    private:
        /// Answers the top step when @p newer brought it back to where it began, which removes it
        Optional<EditStep> Merge(EditStep newer);
        void Append(EditStep step);
        /// Applies every command of the step, the last one first for `Before`; false when any failed
        [[nodiscard]] bool ApplyStep(size_t index, EditSide side, ApplyCommand apply);
        void DropStep(size_t index);

        Vector<EditStep> _steps;  // oldest first
        size_t _position = 0;
        size_t _dropped = 0;  // the steps the cap dropped
        /// Empty when no position the history can reach is the saved document
        Optional<size_t> _savedPosition = size_t{0};
        uint64_t _version = 0;
        bool _isTopOpen = false;
    };

}  // namespace BECore
