#pragma once

#include <BECore/Control/ControlJobs.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <BECore/Utils/Singleton.h>
#include <BECore/Widgets/EditorDocuments.h>
#include <Events/SubscriptionHolder.h>
#include <Widgets/AppDocuments/IAppDocument.h>
#include <Widgets/EditorLayout/EditorCommandAccess.h>
#include <cstdint>

namespace BECore {

    CORE_ENUM(AppDocumentRequest, uint8_t, None, New, Open, Close)

    /// A command of a document kind as the editor runs it
    struct AppDocumentCommandEntry {
        PoolString id;  // `<kind>.<name>`
        IAppDocument* document = nullptr;
        /// `<the kind's title>: <the command's>`
        String title;
        String meaning;                  // of the argument; empty: the command takes none
        EditorCommandArgument argument;  // views `meaning`
        /// Empty for `<kind>.new` and `<kind>.open`, which open the Documents dialog at the kind
        MoveOnlyFunction<AppDocumentResult(StringView)> run;
        /// `AppDocumentCommand::job`
        IControlJobKind* job = nullptr;
        /// Its registration in the control service that ran the command; the entry's end takes the kind away, so a job still running ends `cancelled`
        ControlJobKindHandle jobKind;
    };

    /**
     * @brief The documents of the apps, and the one of them that is open in the editor
     *
     * It outlives the widgets, so a mode switch keeps the open document, its history and its `editor_state` row; it lets them go at
     * `ApplicationCleanUpEvent`. A request that would throw away unsaved changes waits (`HasQuestion`) for `AnswerSave`, `AnswerDiscard` or
     * `AnswerCancel`. Main thread only.
     */
    class AppDocuments : public Singleton<AppDocuments>, public SubscriptionHolder {
    public:
        AppDocuments();
        ~AppDocuments() override = default;

        /// False, with one error line, for a kind that is malformed, taken or the prefix of an engine command
        bool Add(IntrusivePtr<IAppDocument> document);

        /// Adds one document of every registered class; the first call only
        void Discover();

        [[nodiscard]] Span<const IntrusivePtr<IAppDocument>> GetDocuments() const {
            return {_documents.data(), _documents.size()};
        }

        /// Null for a kind nobody added. Never interns: the text may come from a client
        [[nodiscard]] IAppDocument* Find(StringView kind) const;

        /// The first document that is a @p TDocument, or null
        template <typename TDocument>
        [[nodiscard]] TDocument* Find() const {
            for (const IntrusivePtr<IAppDocument>& document : _documents) {
                if (TDocument* const typed = dynamic_cast<TDocument*>(document.Get())) {
                    return typed;
                }
            }
            return nullptr;
        }

        /// The document that is open, or null
        [[nodiscard]] IAppDocument* GetActive() const {
            return _active;
        }

        /// The commands of every kind, `new` and `open` first; an entry keeps its address as long as its document is here
        [[nodiscard]] Span<const UniquePtr<AppDocumentCommandEntry>> GetCommands() const {
            return {_commands.data(), _commands.size()};
        }

        /// Grows whenever GetCommands() changed; 0 while there never was a command
        [[nodiscard]] uint64_t GetCommandsVersion() const {
            return _commandsVersion;
        }

        /// Null for an id that is no command of a kind. Never interns: the text may come from a client
        [[nodiscard]] AppDocumentCommandEntry* FindCommand(StringView id) const;

        /// FindCommand in the registry there is, without making one
        [[nodiscard]] static AppDocumentCommandEntry* FindExistingCommand(StringView id);

        /// Runs the work of @p command, which has a `run`; an error while no document of its kind is open
        AppDocumentResult Run(AppDocumentCommandEntry& command, StringView argument);

        /// A new document of @p document's kind called @p name. A success can also mean that it waits for an answer
        AppDocumentResult RequestNew(IAppDocument& document, StringView name);
        AppDocumentResult RequestOpen(IAppDocument& document, StringView name);
        /// @p id is `kind/name`
        AppDocumentResult RequestOpen(StringView id);
        AppDocumentResult RequestClose();

        /// Grows with every open that failed, so that a caller which only emitted the command can tell whether it did
        [[nodiscard]] uint64_t GetOpenFailureCount() const {
            return _openFailures;
        }

        /// The sentence of the last open that failed; empty while none did
        [[nodiscard]] const String& GetOpenFailure() const {
            return _openFailure;
        }

        [[nodiscard]] bool HasQuestion() const {
            return _pending.request != AppDocumentRequest::None;
        }

        /// Saves the open document and goes on with what waited; a failed Save keeps the question
        AppDocumentResult AnswerSave();
        /// Goes on without saving. A New or Open that fails leaves the open document as it was
        AppDocumentResult AnswerDiscard();
        void AnswerCancel();

        /// Saves the open document; nothing without one. Refused while one of its files is not what the editor last read or wrote
        AppDocumentResult Save();

        /// Save without the check of the files
        AppDocumentResult SaveOverDisk();

        /// Opens the open document again, dropping its unsaved changes; nothing without one. A failure changes nothing
        AppDocumentResult Reload();

        /// Whether the last save was refused for a file that changed on disk, and nothing has answered that since
        [[nodiscard]] bool IsSaveRefusedByDisk() const {
            return _saveRefusedByDisk;
        }

        void DismissSaveRefusal() {
            _saveRefusedByDisk = false;
        }

        /// True for the first call of the run only: the editor opens a document by itself once, not again after a mode switch
        [[nodiscard]] bool TakeStart();

        /// Undoes or redoes one step of the open document; `NothingToDo` unless it is the undo target and takes steps
        EditResult Step(bool redo);

    private:
        struct Pending {
            AppDocumentRequest request = AppDocumentRequest::None;
            IAppDocument* document = nullptr;  // null for Close
            String name;
        };

        /// A file of the open document as the editor last read or wrote it
        struct NotedFile {
            String path;
            Optional<uint64_t> hash;  // empty: there was no file
        };

        AppDocumentResult Write(bool checkDisk);
        /// The sentence that refuses a save, for the first noted file that differs on disk
        [[nodiscard]] Optional<String> FindChangedFile() const;
        void NoteFiles();
        AppDocumentResult Request(AppDocumentRequest request, IAppDocument* document, StringView name);
        AppDocumentResult Perform(const Pending& pending);
        AppDocumentResult PerformPending();
        AppDocumentResult FailOpen(String sentence);
        void CloseActive();
        void AddCommands(IAppDocument& document);
        void AppendRow(Vector<EditorDocumentState>& out) const;
        void OnApplicationCleanUp();

        Vector<IntrusivePtr<IAppDocument>> _documents;
        Vector<UniquePtr<AppDocumentCommandEntry>> _commands;  // after the documents: a `run` may hold its document
        uint64_t _commandsVersion = 0;
        String _openFailure;
        uint64_t _openFailures = 0;
        IAppDocument* _active = nullptr;
        Pending _pending;
        Vector<NotedFile> _noted;
        bool _saveRefusedByDisk = false;
        bool _discovered = false;
        bool _startTaken = false;
        EditorDocumentsHandle _rows;  // last: its source reads the members above
    };

}  // namespace BECore
