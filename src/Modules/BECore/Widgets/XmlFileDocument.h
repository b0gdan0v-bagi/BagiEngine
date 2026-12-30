#pragma once

#include <BECore/Edit/CommandHistory.h>
#include <BECore/File/Path.h>
#include <BECore/Types/Types.h>
#include <BECore/Widgets/ContentDocuments.h>
#include <cstdint>
#include <expected>
#include <pugixml.hpp>

namespace BECore {

    class ContentFindings;
    class FileSystem;
    class XmlDocument;

    /**
     * @brief A document of the `doc_*` methods over one XML file, edited as data: what every such format shares
     *
     * The state is two **normal forms**, each the compact text of one element that the format writes for what an element loads as: that of the file and
     * the current one, which holds the unsaved edits. Every operation reads the file again when its bytes, or what else its forms are made from
     * (ReadDependencies), changed. A write is one step of the document's own history. A save patches the file by what differs between the forms, loads
     * the result to see that it gives the current form, and replaces the file atomically, in the content overlay if one is set. Main thread only.
     */
    class XmlFileDocument : public ContentDocument {
    public:
        /**
         * @brief Reads the file, or takes in what changed in it since it was last read; every operation below does it first
         *
         * `not_editable`, with the reason, for a file that is gone or does not load; the document then keeps what it holds.
         */
        [[nodiscard]] std::expected<void, ControlError> Refresh();

        /// Whether the document loads otherwise than the file did when last read
        [[nodiscard]] bool HasUnsavedEdits() const {
            return _current != _base;
        }

        [[nodiscard]] std::expected<Vector<String>, ControlError> Save() final;

        [[nodiscard]] bool LastSaveLostEdits() const final {
            return _lastSaveLostEdits;
        }

        /// The bytes of the file as it was last read or saved
        [[nodiscard]] const String& GetFileText() const {
            return _fileText;
        }

        /**
         * @brief Writes @p text, bytes the file once had, as the file, so that a way back of a save returns the layout (comments, spelling) it dropped
         *
         * Refused, with the file unchanged, when @p text does not load as the current form, which is then to be saved by Save().
         */
        [[nodiscard]] std::expected<void, ControlError> RestoreFileText(StringView text);

        /// The reason for a file whose bytes @p text failed to parse with @p parsed, its line named: for a DescribeParseError() and a reader of the same format
        [[nodiscard]] static String DescribeParseFailure(StringView text, const pugi::xml_parse_result& parsed);

        /// The history of the writes, after a Refresh(): a change of the file has dropped its steps
        [[nodiscard]] std::expected<CommandHistory*, ControlError> GetHistory() final;

        [[nodiscard]] CommandHistory* PeekSteps() final {
            return &_history;
        }

        /// The history as it is, with no Refresh() and so no read of the file: for a window that asks every frame. Empty for a document never read
        [[nodiscard]] const CommandHistory& PeekHistory() const {
            return _history;
        }

        /**
         * @brief A number that moves exactly when the current form does: a write, an undo, a redo, a jump, a Refresh() that took in a change of the file
         *
         * Never moves for a read, a write that changes nothing or a Refresh() of a file that did not change. No I/O.
         */
        [[nodiscard]] uint64_t GetRevision() const {
            return _revision;
        }
        [[nodiscard]] std::expected<EditResult, ControlError> JumpTo(size_t position) final;

        /// Takes back the newest write that is applied; `NothingToDo` also after a change of the file, which drops the steps
        [[nodiscard]] std::expected<EditResult, ControlError> Undo();

        /// Applies the write the last Undo() took back
        [[nodiscard]] std::expected<EditResult, ControlError> Redo();

    protected:
        /// @p fileSystem outlives the document. Nothing is read before the first Refresh() or operation
        explicit XmlFileDocument(const FileSystem& fileSystem) : _fileSystem(fileSystem) {}

        [[nodiscard]] const FileSystem& GetFileSystem() const {
            return _fileSystem;
        }

        /// The current normal form; empty before the first read
        [[nodiscard]] StringView GetForm() const {
            return _current;
        }

        /// The file of the virtual path @p path as FindFile() answers it, for a format whose document is a file of the mount points
        [[nodiscard]] std::expected<Path, String> FindMountedFile(StringView path) const;

        /// Parses a normal form, which the format wrote, into @p out
        static void ParseForm(pugi::xml_document& out, StringView form);

        /// Makes @p form the current one by a step of the history called @p label; the form held already is no step
        void Commit(String form, StringView label);

        /// A line the next Save() that succeeds answers, once however often it is added before that
        void NoteForNextSave(StringView note);

        /**
         * @brief A Save() that writes nothing, for a check: reads the file as every operation does and patches a copy of it
         *
         * A save that would fail is a `RoundTrip` error of @p findings, an element it would rewrite a `SaveNote` warning. The unsaved edits and the notes
         * for the next save stay.
         *
         * @return The text a save would leave in the file, laid out by the writer alone; the current form when the save would fail. `not_editable` as
         * Refresh()
         */
        [[nodiscard]] std::expected<String, ControlError> DryRunSave(ContentFindings& findings);

    private:
        /// The document in a log line
        [[nodiscard]] virtual String LogName() const = 0;

        /// The document in a message for a client
        [[nodiscard]] virtual String ClientName() const = 0;

        /// The file to read, whose changes a save writes; the reason when there is none to edit
        [[nodiscard]] virtual std::expected<Path, String> FindFile() const = 0;

        /// The reason for a file whose bytes @p text are no XML
        [[nodiscard]] virtual String DescribeParseError(StringView text) const;

        /// The normal form of what @p root, the document element of a file with the bytes @p text, loads as; the reason when it is not to be edited
        [[nodiscard]] virtual std::expected<String, String> LoadForm(pugi::xml_node root, StringView text) const = 0;

        /**
         * @brief What the forms of a file with the bytes @p text are made from besides those bytes, as text: when it moves, the file is taken in again as
         * a changed one. Asked by every operation
         *
         * The reason when the unsaved edits cannot be taken onto it as it is now: they wait. Empty for a format that reads its file alone.
         */
        [[nodiscard]] virtual std::expected<String, String> ReadDependencies(StringView /*text*/) {
            return String();
        }

        /// Edits @p root, the document element of a file, by what differs between the two forms
        virtual void PatchRoot(pugi::xml_node root, StringView current, StringView base) = 0;

        /**
         * @brief Puts @p form in the place of @p root, for a patch that did not give it; @p root is not used afterwards
         *
         * Answers the note of the save, or nothing, with the file unchanged, for a format or a file that is not rewritten whole: the save then fails.
         */
        [[nodiscard]] virtual Optional<String> RewriteRoot(pugi::xml_node root, StringView form) = 0;

        /// Why RewriteRoot() answered nothing, for the message of the failed save; empty when the format has no more to say
        [[nodiscard]] virtual String DescribeRewriteRefusal() const {
            return {};
        }

        /**
         * @brief The current form for a file that changed while edits wait: @p root is its document element, which loads as @p loaded
         *
         * A format merges its edits (@p current against @p base) into it, or drops them by answering @p loaded. The steps are dropped either way.
         */
        [[nodiscard]] virtual String TakeInChange(pugi::xml_node root, StringView current, StringView base, const String& loaded) = 0;

        /**
         * @brief What is wrong with the current form, as a line each: asked by Save() before it patches anything, once the file is read and edits wait
         *
         * A non-empty answer is `save_failed` naming the first of them, with the file and the edits untouched. Read GetForm() and what the last read noted; no I/O, so a
         * check that is run twice gives the same answer. Not asked when nothing is unsaved. Empty for a format whose reader takes anything it loads.
         */
        [[nodiscard]] virtual Vector<String> FindSaveProblems() const {
            return {};
        }

        /// Appends the notes of a save that wrote the file
        virtual void AppendSaveNotes(Vector<String>& /*notes*/) {}

        /// The current form moved: a write, an undo, a redo, a jump or a change of the file taken in. Called inside the operation, where a changed
        /// file has not become the base yet: read GetForm() alone
        virtual void OnCurrentChanged() {}

        /// Refresh(), answering the file that was read
        [[nodiscard]] std::expected<Path, ControlError> ReadFile();
        /// Makes @p document, an empty one, the file with the unsaved edits, which loads as the current form. Answers the note of an element that had to
        /// be rewritten, and `save_failed` when no such text can be made
        [[nodiscard]] std::expected<Optional<String>, ControlError> PatchCopy(XmlDocument& document);
        /// For a file just written as the current form: it becomes the base and the saved point of the history
        void TakeCurrentAsSaved();
        bool Apply(IEditCommand& command, EditSide side);
        /// Makes @p form the current one, and moves the revision when that changes it
        void SetCurrent(String form);

        const FileSystem& _fileSystem;
        // The state is data: two normal forms
        String _base;          ///< What the file loads as
        String _current;       ///< The base with the unsaved edits
        String _fileText;      ///< The bytes _base was read from; empty before the first read
        String _dependencies;  ///< What ReadDependencies() answered for _fileText when _base was read
        Vector<String> _pendingNotes;
        CommandHistory _history;
        uint64_t _revision = 0;
        bool _lastSaveLostEdits = false;
    };

}  // namespace BECore
