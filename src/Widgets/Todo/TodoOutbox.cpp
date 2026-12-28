#include "TodoOutbox.h"

#include <BECore/Control/ControlParams.h>
#include <BECore/Control/JsonTape.h>
#include <BECore/Control/JsonView.h>
#include <BECore/Control/JsonWriter.h>
#include <BECore/File/File.h>
#include <Widgets/EditorLayout/EditorFileLock.h>
#include <Widgets/Todo/TodoStoreJson.h>
#include <Widgets/Todo/TodoText.h>

namespace BECore {

    namespace {

        constexpr StringView kBadSuffix = ".bad";
        constexpr int kWriteIndent = 2;
        constexpr int kMaxBadCopies = 100;
        constexpr StringView kDefaultRefusal = "the store refused the entry";
        /// What a row costs in the file beyond the body of the request: the indent, the `refusal` and the commas
        constexpr size_t kRowOverheadBytes = 1024;
        /// The share of the file's limit Add() fills: the file is indented and the compact size is only an estimate of it
        constexpr size_t kAddBudgetBytes = kMaxTodoOutboxFileBytes / 2;

        size_t RowBytes(const TodoNewEntry& entry) {
            return WriteTodoNewEntry(entry).size() + kRowOverheadBytes;
        }

        /// The name of the @p number th copy next to @p file, from 1: `.bad`, `.bad.2`, ...
        Path BadPath(const Path& file, int number) {
            return Path(number == 1 ? Format("{}{}", file.View(), kBadSuffix) : Format("{}{}.{}", file.View(), kBadSuffix, number));
        }

        /// The copy next to @p file that holds @p text already: the file is read again and again while it is not written over
        Optional<Path> FindCopy(const Path& file, const String& text) {
            for (int number = 1; number <= kMaxBadCopies; ++number) {
                const Path candidate = BadPath(file, number);
                if (!GetFileInfo(candidate.View())) {
                    break;
                }
                if (const auto held = ReadTextFile(candidate.View(), kMaxTodoOutboxFileBytes); held && *held == text) {
                    return candidate;
                }
            }
            return std::nullopt;
        }

        /// A name next to @p file for the copy of an unusable file that no earlier copy has
        std::expected<Path, String> FreeBadPath(const Path& file) {
            for (int number = 1; number <= kMaxBadCopies; ++number) {
                const Path candidate = BadPath(file, number);
                if (!GetFileInfo(candidate.View())) {
                    return candidate;
                }
            }
            return std::unexpected(Format("{} cannot be put aside: {} copies of it are kept already; remove the old ones", kTodoOutboxFile, kMaxBadCopies));
        }

        /// The outbox starts empty: the file is moved to a name of its own, so nothing the person wrote is lost
        std::expected<TodoOutboxLoad, String> MoveAside(const Path& file, StringView why) {
            auto target = FreeBadPath(file);
            if (!target) {
                return std::unexpected(std::move(target.error()));
            }
            if (const auto moved = RenameFile(file.View(), target->View()); !moved) {
                return std::unexpected(Format("{} {} and could not be put aside, so it is left as it is: {}", kTodoOutboxFile, why, moved.error()));
            }
            LOG_WARNING("Todo outbox: {} {}; kept as '{}'", kTodoOutboxFile, why, target->View());
            TodoOutboxLoad load;
            load.notice = Format("{} {}; it was kept as {} and the outbox starts empty", kTodoOutboxFile, why, PathFilename(target->View()));
            return load;
        }

        /// The text of an optional member of a row, cut; empty when it is missing or no text
        String ReadRowText(JsonView row, StringView key, size_t limit) {
            String text;
            const Optional<JsonView> found = FindParam(row, key);
            if (!found || !found->IsString() || !found->ReadText(text)) {
                return {};
            }
            return String(CutTodoText(text, limit));
        }

        std::expected<EditorFileLock, String> LockOutbox(const Path& userDirectory) {
            auto lock = EditorFileLock::Acquire(userDirectory / kTodoOutboxLockFile);
            if (!lock) {
                return std::unexpected(Format("The waiting entries cannot be locked: {}", lock.error()));
            }
            return lock;
        }

        /// ReadTodoOutbox for a caller that holds the lock
        std::expected<TodoOutboxLoad, String> ReadLockedOutbox(const Path& userDirectory) {
            const Path file = userDirectory / kTodoOutboxFile;
            const Optional<FileInfo> info = GetFileInfo(file.View());
            if (!info) {
                return TodoOutboxLoad{};
            }
            if (!IsPrivateFile(file.View())) {
                return std::unexpected(
                    Format("{} can be read by other users: make it readable by you alone (chmod 600); until then the waiting entries are neither shown nor replaced", kTodoOutboxFile));
            }
            if (info->size > kMaxTodoOutboxFileBytes) {
                return MoveAside(file, "is too big to be an outbox");
            }
            const auto text = ReadTextFile(file.View(), kMaxTodoOutboxFileBytes);
            if (!text) {
                return std::unexpected(Format("{} cannot be read, so the waiting entries are neither shown nor replaced", kTodoOutboxFile));
            }

            JsonTape tape;
            if (!tape.Parse(WithoutTodoBom(*text))) {
                return MoveAside(file, "is no JSON");
            }
            const JsonView root(tape, 0);
            if (!root.IsObject()) {
                return MoveAside(file, "holds no JSON object");
            }
            if (const Optional<int64_t> version = GetParamInt(root, "version"); version && *version > kTodoOutboxVersion) {
                return MoveAside(file, "was written by a newer editor");
            }
            const Optional<JsonView> entries = FindParam(root, "entries");
            if (entries && !entries->IsArray()) {
                return MoveAside(file, "holds no list of entries");
            }

            TodoOutboxLoad load;
            load.outbox.Extra().Assign(root, {"entries", "version"});
            uint32_t kept = 0;
            uint32_t left = 0;
            if (entries) {
                for (const JsonView row : entries->Items()) {
                    auto entry = ParseTodoNewEntry(row.Raw());
                    String refusal;
                    String store;
                    bool sent = false;
                    if (entry) {
                        refusal = ReadRowText(row, "refusal", kMaxTodoRefusalBytes);
                        store = ReadRowText(row, "store", kMaxTodoContextPathBytes);
                        sent = GetParamBool(row, "sent").value_or(false);
                    }
                    if (entry && load.outbox.Restore(std::move(*entry), std::move(refusal), std::move(store), sent)) {
                        ++kept;
                    } else {
                        ++left;
                    }
                }
            }
            if (left > 0) {
                // The rows that were fine are shown, so the file is copied and not moved: the editor may close before it writes the outbox again
                Optional<Path> copy = FindCopy(file, *text);
                if (!copy) {
                    auto free = FreeBadPath(file);
                    if (!free) {
                        return std::unexpected(std::move(free.error()));
                    }
                    if (const auto written = WritePrivateFile(free->View(), *text); !written) {
                        return std::unexpected(Format("{} holds {} entries that cannot be read and no copy of it could be kept, so it is left as it is: {}", kTodoOutboxFile, left, written.error()));
                    }
                    LOG_WARNING("Todo outbox: {} of the entries of {} were not read ({} kept); a copy is '{}'", left, kTodoOutboxFile, kept, free->View());
                    copy = std::move(*free);
                }
                load.notice = Format("{} of the waiting entries could not be read; the file was copied to {}", left, PathFilename(copy->View()));
            }
            return load;
        }

    }  // namespace

    std::expected<void, String> TodoOutbox::Add(TodoNewEntry entry, String store) {
        if (entry.id.empty() || entry.title.empty()) {
            return std::unexpected(String("The entry has no title."));
        }
        if (_items.size() >= kMaxTodoOutbox) {
            return std::unexpected(Format("There are {} entries waiting to be sent; send or discard some first.", kMaxTodoOutbox));
        }
        if (Find(entry.id) != nullptr) {
            return std::unexpected(String("An entry with this id is waiting to be sent already."));
        }
        size_t bytes = RowBytes(entry);
        for (const TodoOutboxItem& item : _items) {
            bytes += RowBytes(item.entry);
        }
        if (bytes > kAddBudgetBytes) {
            return std::unexpected(String("The waiting entries are too big to keep another one; send or discard some first."));
        }
        _items.push_back(TodoOutboxItem{std::move(entry), TodoOutboxState::Waiting, {}, std::move(store), false});
        ++_version;
        return {};
    }

    bool TodoOutbox::Restore(TodoNewEntry entry, String refusal, String store, bool sent) {
        if (_items.size() >= kMaxTodoOutbox || Find(entry.id) != nullptr) {
            return false;
        }
        const TodoOutboxState state = refusal.empty() ? TodoOutboxState::Waiting : TodoOutboxState::Refused;
        _items.push_back(TodoOutboxItem{std::move(entry), state, std::move(refusal), std::move(store), sent});
        ++_version;
        return true;
    }

    const TodoOutboxItem* TodoOutbox::Find(StringView id) const {
        for (const TodoOutboxItem& item : _items) {
            if (item.entry.id == id) {
                return &item;
            }
        }
        return nullptr;
    }

    TodoOutboxItem* TodoOutbox::FindMutable(StringView id) {
        for (TodoOutboxItem& item : _items) {
            if (item.entry.id == id) {
                return &item;
            }
        }
        return nullptr;
    }

    const TodoOutboxItem* TodoOutbox::NextToSend(StringView store) const {
        if (store.empty()) {
            return nullptr;
        }
        for (const TodoOutboxItem& item : _items) {
            if (item.state == TodoOutboxState::Waiting && item.store == store) {
                return &item;
            }
        }
        return nullptr;
    }

    bool TodoOutbox::SetStore(StringView id, StringView store) {
        TodoOutboxItem* item = FindMutable(id);
        if (item == nullptr) {
            return false;
        }
        if (item->store != store) {
            item->store = String(store);
            ++_version;
        }
        return true;
    }

    bool TodoOutbox::MarkSent(StringView id, bool sent) {
        TodoOutboxItem* item = FindMutable(id);
        if (item == nullptr) {
            return false;
        }
        if (item->sent != sent) {
            item->sent = sent;
            ++_version;
        }
        return true;
    }

    bool TodoOutbox::Rename(StringView id, String newId) {
        if (newId.empty() || Find(newId) != nullptr) {
            return false;
        }
        TodoOutboxItem* item = FindMutable(id);
        if (item == nullptr) {
            return false;
        }
        item->entry.id = std::move(newId);
        item->state = TodoOutboxState::Waiting;
        item->sent = false;
        ++_version;
        return true;
    }

    bool TodoOutbox::MarkSending(StringView id) {
        TodoOutboxItem* item = FindMutable(id);
        if (item == nullptr || item->state != TodoOutboxState::Waiting) {
            return false;
        }
        item->state = TodoOutboxState::Sending;
        ++_version;
        return true;
    }

    bool TodoOutbox::OnDone(StringView id) {
        return Remove(id);
    }

    bool TodoOutbox::OnOffline(StringView id) {
        TodoOutboxItem* item = FindMutable(id);
        if (item == nullptr || item->state != TodoOutboxState::Sending) {
            return false;
        }
        item->state = TodoOutboxState::Waiting;
        ++_version;
        return true;
    }

    bool TodoOutbox::OnRefused(StringView id, StringView text) {
        TodoOutboxItem* item = FindMutable(id);
        if (item == nullptr || item->state != TodoOutboxState::Sending) {
            return false;
        }
        const StringView cut = CutTodoText(text, kMaxTodoRefusalBytes);
        item->refusal = cut.empty() ? String(kDefaultRefusal) : String(cut);
        item->state = TodoOutboxState::Refused;
        ++_version;
        return true;
    }

    bool TodoOutbox::Retry(StringView id) {
        TodoOutboxItem* item = FindMutable(id);
        if (item == nullptr || item->state != TodoOutboxState::Refused) {
            return false;
        }
        item->state = TodoOutboxState::Waiting;
        item->refusal.clear();
        ++_version;
        return true;
    }

    bool TodoOutbox::Discard(StringView id) {
        const TodoOutboxItem* item = Find(id);
        return item != nullptr && item->state != TodoOutboxState::Sending && Remove(id);
    }

    Optional<TodoNewEntry> TodoOutbox::TakeForEdit(StringView id) {
        const TodoOutboxItem* item = Find(id);
        if (item == nullptr || item->state != TodoOutboxState::Refused) {
            return std::nullopt;
        }
        TodoNewEntry entry = item->entry;
        Remove(id);
        return entry;
    }

    bool TodoOutbox::Remove(StringView id) {
        for (auto item = _items.begin(); item != _items.end(); ++item) {
            if (item->entry.id == id) {
                _items.erase(item);
                ++_version;
                return true;
            }
        }
        return false;
    }

    std::expected<TodoOutboxLoad, String> ReadTodoOutbox(const Path& userDirectory) {
        if (userDirectory.Empty() || !GetFileInfo((userDirectory / kTodoOutboxFile).View())) {
            return TodoOutboxLoad{};
        }
        const auto lock = LockOutbox(userDirectory);
        if (!lock) {
            return std::unexpected(lock.error());
        }
        return ReadLockedOutbox(userDirectory);
    }

    std::expected<void, String> WriteTodoOutbox(const Path& userDirectory, const TodoOutbox& outbox) {
        if (userDirectory.Empty()) {
            return std::unexpected(String("there is no folder to keep the waiting entries in"));
        }
        JsonMemberMap members = outbox.Extra();
        members.SetWith("entries", [&outbox](JsonWriter& writer) {
            writer.BeginArray();
            for (const TodoOutboxItem& item : outbox.Items()) {
                WriteTodoNewEntryObject(writer, item.entry, item.state == TodoOutboxState::Refused ? StringView(item.refusal) : StringView(), item.store, item.sent);
            }
            writer.EndArray();
        });
        members.SetWith("version", [](JsonWriter& writer) { writer.Value(kTodoOutboxVersion); });
        String text;
        JsonWriter writer(text, kWriteIndent);
        members.Write(writer);
        text += '\n';
        if (text.size() > kMaxTodoOutboxFileBytes) {
            return std::unexpected(Format("the waiting entries are too big to be kept in {}", kTodoOutboxFile));
        }
        const Path file = userDirectory / kTodoOutboxFile;
        return WritePrivateFile(file.View(), text);
    }

    std::expected<TodoOutboxLoad, String> ChangeTodoOutbox(const Path& userDirectory, TodoOutboxChange change) {
        if (userDirectory.Empty()) {
            return std::unexpected(String("there is no folder to keep the waiting entries in"));
        }
        const auto lock = LockOutbox(userDirectory);
        if (!lock) {
            return std::unexpected(lock.error());
        }
        std::expected<TodoOutboxLoad, String> load = ReadLockedOutbox(userDirectory);
        if (!load) {
            return load;
        }
        const uint32_t version = load->outbox.GetVersion();
        if (std::expected<void, String> changed = change(load->outbox); !changed) {
            return std::unexpected(std::move(changed.error()));
        }
        if (load->outbox.GetVersion() != version) {
            if (std::expected<void, String> written = WriteTodoOutbox(userDirectory, load->outbox); !written) {
                return std::unexpected(std::move(written.error()));
            }
        }
        return load;
    }

}  // namespace BECore
