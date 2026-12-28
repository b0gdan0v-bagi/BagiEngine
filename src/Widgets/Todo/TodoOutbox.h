#pragma once

#include <BECore/Control/JsonMemberMap.h>
#include <BECore/File/Path.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <BECore/Utils/FunctionRef.h>
#include <Widgets/Todo/TodoStoreTypes.h>
#include <cstdint>
#include <expected>

namespace BECore {

    /// The person's entries that are not in the store yet, in the editor's user folder
    inline constexpr StringView kTodoOutboxFile = "todo-outbox.json";

    /// Held (`EditorFileLock`) by whoever reads or writes the outbox file: the running editors share it
    inline constexpr StringView kTodoOutboxLockFile = "todo-outbox.json.lock";

    /// Held by the editor whose request with an outbox entry is on its way, so no other editor sends one meanwhile
    inline constexpr StringView kTodoSendLockFile = "todo-outbox.send.lock";

    /// The most entries the outbox holds; the form says why a 51st is refused instead of growing without bound
    inline constexpr size_t kMaxTodoOutbox = 50;

    /// The largest outbox file that is read. A bigger one is moved aside, so a damaged or foreign file never fills the editor's memory. Add()
    /// keeps what it holds well below it, so the file the editor writes is always one it reads back
    inline constexpr size_t kMaxTodoOutboxFileBytes = 4 * 1024 * 1024;

    /// The version of the file's layout
    inline constexpr int kTodoOutboxVersion = 1;

    /// Waiting: to be sent; Sending: a request is on its way; Refused: the store said no, the person decides (never retried by itself)
    CORE_ENUM(TodoOutboxState, uint8_t, Waiting, Sending, Refused)

    struct TodoOutboxItem {
        TodoNewEntry entry;
        TodoOutboxState state = TodoOutboxState::Waiting;
        /// A sentence for the person, only for Refused
        String refusal;
        /// The address of the store it is for; empty when none is known, and then only a person's word sends it
        String store;
        /// A try may have reached the store and no answer said it was not taken, so the store may hold the entry already
        bool sent = false;
    };

    /**
     * @brief The entries the person filed that the store has not taken yet: kept in the order they were added and on disk, so a closed editor, an
     * offline store or a refusal loses nothing.
     *
     * Pure state, no network, no clock and no file (ReadTodoOutbox and WriteTodoOutbox are the file). Main thread only. The caller sends: it
     * takes NextToSend(), calls MarkSent() and writes that, then MarkSending() and, when the store has answered, OnDone(), OnOffline() or
     * OnRefused(). A Sending item is not on disk
     * as such: the file does not know it, so one found there after a crash is Waiting again. GetVersion() moves on every change, so the
     * caller writes the file and rebuilds its rows only then.
     *
     * The entries are the person's text and the log tail: nothing here reaches a log line or a sentence.
     */
    class TodoOutbox {
    public:
        /// Appends @p entry as Waiting for the store at @p store. Refused with a sentence when the outbox is full, holds as much as the file may,
        /// or has an entry with the same id (an id is how the store knows an entry)
        [[nodiscard]] std::expected<void, String> Add(TodoNewEntry entry, String store = {});

        /// Puts back an item read from the file (`refusal` not empty: Refused). False, and nothing changes, for a duplicate id or a full outbox
        bool Restore(TodoNewEntry entry, String refusal, String store = {}, bool sent = false);

        [[nodiscard]] const Vector<TodoOutboxItem>& Items() const {
            return _items;
        }

        [[nodiscard]] const TodoOutboxItem* Find(StringView id) const;

        /// The oldest Waiting item for the store at @p store, or null (always for an empty @p store). The pointer is valid until the next change
        [[nodiscard]] const TodoOutboxItem* NextToSend(StringView store) const;

        /// The item is for the store at @p store from now on. False for an id that is not there
        bool SetStore(StringView id, StringView store);

        /// Sets `sent` of the item. False for an id that is not there
        bool MarkSent(StringView id, bool sent);

        /// Gives an item whose id the store holds another one: it is Waiting and no try of it is on record. False, and nothing changes, for an
        /// id that is not there or a @p newId that is empty or taken
        bool Rename(StringView id, String newId);

        /// Waiting to Sending. False for an id that is not there or not Waiting
        bool MarkSending(StringView id);

        /// The store took the entry: it is removed. False for an id that is not there
        bool OnDone(StringView id);

        /// The request did not reach the store: a Sending item is Waiting again
        bool OnOffline(StringView id);

        /// The store said no: a Sending item is Refused and stays so until Retry(), TakeForEdit() or Discard(). The sentence is cut and never empty
        bool OnRefused(StringView id, StringView text);

        /// Refused to Waiting
        bool Retry(StringView id);

        /// Removes an item that is not Sending (its request is on its way and its answer would find nothing)
        bool Discard(StringView id);

        /// A Refused item leaves the outbox and its entry is given back: the person's edit of it takes its place in the same change
        [[nodiscard]] Optional<TodoNewEntry> TakeForEdit(StringView id);

        [[nodiscard]] uint32_t GetVersion() const {
            return _version;
        }

        /// The keys of the file this build does not know, written back with it
        [[nodiscard]] JsonMemberMap& Extra() {
            return _extra;
        }

        [[nodiscard]] const JsonMemberMap& Extra() const {
            return _extra;
        }

    private:
        TodoOutboxItem* FindMutable(StringView id);
        bool Remove(StringView id);

        Vector<TodoOutboxItem> _items;
        JsonMemberMap _extra;
        uint32_t _version = 0;
    };

    /// What reading the file gave: the outbox, and a sentence for the person when something of the file was not usable (empty otherwise)
    struct TodoOutboxLoad {
        TodoOutbox outbox;
        String notice;
    };

    /**
     * @brief Reads `todo-outbox.json` of @p userDirectory: an empty outbox when there is no folder or no file.
     *
     * A file that is there is read under kTodoOutboxLockFile, since the read may move it aside; with none, nothing is made on disk. A lock that is
     * not free in time is an error too.
     *
     * The error says the file was not touched and the outbox must not be written until it is dealt with: others can read it (`IsPrivateFile`; the
     * person fixes the mode, as for `todo-login.json`), it could not be read, or it could not be moved aside. A file that does not parse, has a
     * newer `version`, is over kMaxTodoOutboxFileBytes or holds no list is moved to `todo-outbox.json.bad` (a free name: `.bad`, `.bad.2`, ...; an
     * earlier one is never overwritten) and the outbox starts empty, the notice saying so. A file with rows that are no entry, repeat an id or
     * pass kMaxTodoOutbox is read for the rows that are fine and a copy of it is kept the same way (none when a copy holds that text already). A UTF-8 byte order mark is skipped, unknown keys
     * are kept. The sentences name files and counts, never the text of an entry.
     */
    [[nodiscard]] std::expected<TodoOutboxLoad, String> ReadTodoOutbox(const Path& userDirectory);

    /// Writes @p outbox to `todo-outbox.json` (sorted keys, indent 2, readable by the user alone, the old file kept when the write fails). Refused
    /// with a sentence when the text would pass kMaxTodoOutboxFileBytes. It takes no lock and replaces what is there: a change of the outbox that
    /// other editors share goes through ChangeTodoOutbox
    [[nodiscard]] std::expected<void, String> WriteTodoOutbox(const Path& userDirectory, const TodoOutbox& outbox);

    /// One change of an outbox; an error says it was not made and nothing is to be written
    using TodoOutboxChange = FunctionRef<std::expected<void, String>(TodoOutbox&)>;

    /**
     * @brief Makes @p change on the outbox as the file of @p userDirectory holds it now, under kTodoOutboxLockFile, so no other editor's change is lost
     *
     * The file is written only when @p change moved the outbox's version. The result is what the file holds after it, with the notice of the read.
     * An error of @p change, of the lock or of the read writes nothing, and so does an empty @p userDirectory. @p change gets no Sending item (the
     * file does not know the state) and must not read or change the outbox file itself: the lock is not recursive.
     */
    [[nodiscard]] std::expected<TodoOutboxLoad, String> ChangeTodoOutbox(const Path& userDirectory, TodoOutboxChange change);

}  // namespace BECore
