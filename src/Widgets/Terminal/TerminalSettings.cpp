#include "TerminalSettings.h"

#include <BECore/Control/ControlParams.h>
#include <BECore/Control/JsonTape.h>
#include <BECore/Control/JsonView.h>
#include <BECore/Text/Utf8.h>
#include <Widgets/EditorLayout/EditorUserFile.h>

namespace BECore {

    namespace {

        constexpr StringView kLauncherKey = "launcher";
        constexpr StringView kChatsKey = "chats";
        constexpr StringView kNextChatIdKey = "nextChatId";
        constexpr StringView kIdKey = "id";
        constexpr StringView kKindKey = "kind";
        constexpr StringView kTitleKey = "title";
        constexpr StringView kSlotKey = "slot";
        constexpr StringView kLockSuffix = ".lock";
        constexpr StringView kSlotLockName = "terminal-chats";

        /// A chat entry, none when it is no object or one of its three members is missing or has the wrong type
        Optional<TerminalRestoredChat> ReadChat(JsonView item) {
            if (!item.IsObject()) {
                return std::nullopt;
            }
            const Optional<int64_t> id = GetParamInt(item, kIdKey);
            const Optional<String> kindKey = GetParamString(item, kKindKey);
            const Optional<String> title = GetParamString(item, kTitleKey);
            if (!id || !kindKey || !title || *id <= 0 || *id >= std::numeric_limits<TerminalChatId>::max()) {
                return std::nullopt;
            }
            const Optional<TerminalLauncherKind> kind = FindTerminalLauncherByKey(*kindKey);
            if (!kind) {
                return std::nullopt;
            }
            const int64_t slot = GetParamInt(item, kSlotKey).value_or(1);
            const bool knownSlot = slot >= 1 && slot <= kMaxTerminalChatSlots;
            return TerminalRestoredChat{static_cast<TerminalChatId>(*id), *kind, CleanTerminalChatTitle(*title), knownSlot ? static_cast<uint32_t>(slot) : 1};
        }

        std::expected<EditorFileLock, String> LockSettings(const Path& file, uint32_t waitMs = kEditorFileLockWaitMs) {
            return EditorFileLock::Acquire(Path(Format("{}{}", file.View(), kLockSuffix)), waitMs);
        }

        size_t CountOfSlot(const Vector<TerminalRestoredChat>& chats, uint32_t slot) {
            return static_cast<size_t>(std::count_if(chats.begin(), chats.end(), [slot](const TerminalRestoredChat& chat) { return chat.slot == slot; }));
        }

        bool HasId(const Vector<TerminalRestoredChat>& chats, TerminalChatId id) {
            return std::any_of(chats.begin(), chats.end(), [id](const TerminalRestoredChat& chat) { return chat.id == id; });
        }

        /// Two editors that ran at once can have given the same id, and an id is a window's
        void MakeIdsUnique(TerminalSettings& settings) {
            for (const TerminalRestoredChat& chat : settings.chats) {
                settings.nextChatId = std::max(settings.nextChatId, chat.id + 1);
            }
            for (size_t i = 1; i < settings.chats.size(); ++i) {
                const TerminalChatId id = settings.chats[i].id;
                const auto end = settings.chats.begin() + static_cast<std::ptrdiff_t>(i);
                if (std::any_of(settings.chats.begin(), end, [id](const TerminalRestoredChat& earlier) { return earlier.id == id; })) {
                    settings.chats[i].id = settings.nextChatId++;
                }
            }
        }

        void ReadFrom(JsonView root, TerminalSettings& settings) {
            settings.extra.Assign(root, {kLauncherKey, kChatsKey, kNextChatIdKey});
            if (const Optional<JsonView> chats = FindParam(root, kChatsKey); chats && chats->IsArray()) {
                for (const JsonView item : chats->Items()) {
                    if (Optional<TerminalRestoredChat> chat = ReadChat(item)) {
                        settings.chats.push_back(std::move(*chat));
                    }
                }
            }
            if (const Optional<int64_t> next = GetParamInt(root, kNextChatIdKey); next && *next > 0 && *next < std::numeric_limits<TerminalChatId>::max()) {
                settings.nextChatId = static_cast<TerminalChatId>(*next);
            }
            if (const Optional<String> key = GetParamString(root, kLauncherKey)) {
                if (const Optional<TerminalLauncherKind> kind = FindTerminalLauncherByKey(*key)) {
                    settings.launcher = *kind;
                }
            }
        }

    }  // namespace

    TerminalSettings ParseTerminalSettings(StringView text) {
        TerminalSettings settings;
        JsonTape tape;
        if (!tape.Parse(Utf8::WithoutByteOrderMark(text))) {
            return settings;
        }
        const JsonView root(tape, 0);
        if (root.IsObject()) {
            ReadFrom(root, settings);
        }
        return settings;
    }

    TerminalSettings LoadTerminalSettings(const Path& file) {
        TerminalSettings settings;
        if (file.Empty()) {
            return settings;
        }
        String text;
        JsonTape tape;
        const UserFileState state = ReadEditorJsonFile(file, text, tape);
        settings.broken = state == UserFileState::Broken;
        settings.unread = state == UserFileState::Unreadable;
        if (state == UserFileState::Text) {
            ReadFrom(JsonView(tape, 0), settings);
        }
        return settings;
    }

    std::expected<void, String> WriteTerminalSettings(const Path& file, TerminalSettings& settings) {
        if (file.Empty()) {
            return std::unexpected(String("There is no folder for the editor settings"));
        }
        JsonMemberMap content = settings.extra;
        content.SetWith(kLauncherKey, [&settings](JsonWriter& writer) { writer.Value(GetTerminalLauncherKey(settings.launcher)); });
        content.SetWith(kNextChatIdKey, [&settings](JsonWriter& writer) { writer.Value(static_cast<int64_t>(settings.nextChatId)); });
        content.SetWith(kChatsKey, [&settings](JsonWriter& writer) {
            writer.BeginArray();
            for (const TerminalRestoredChat& chat : settings.chats) {
                writer.BeginObject();
                writer.Member(kIdKey, static_cast<int64_t>(chat.id));
                writer.Member(kKindKey, GetTerminalLauncherKey(chat.kind));
                writer.Member(kTitleKey, StringView(chat.title.data(), chat.title.size()));
                writer.Member(kSlotKey, static_cast<int64_t>(chat.slot));
                writer.EndObject();
            }
            writer.EndArray();
        });
        std::expected<void, String> written = WriteEditorJsonFile(file, content);
        if (written) {
            settings.broken = false;
        }
        return written;
    }

    TerminalSettings TerminalChatStore::Open(Path file) {
        _file = std::move(file);
        if (_file.Empty()) {
            return {};
        }
        // Held over the read and the slots: an editor that ends meanwhile cannot have written after what is read here
        const std::expected<EditorFileLock, String> lock = LockSettings(_file);
        TerminalSettings settings = LoadTerminalSettings(_file);
        _unread = settings.unread;
        if (lock) {
            for (uint32_t number = 1; number <= kMaxTerminalChatSlots && _ownSlot == 0; ++number) {
                _ownSlot = TakeSlot(number) ? number : 0;
            }
        }
        if (_ownSlot == 0) {
            const String reason = lock ? String("too many running editors have chats") : lock.error();
            LOG_WARNING("Terminal: the chats are neither brought back nor remembered: {}", reason);
            settings.chats.clear();
            return settings;
        }
        size_t count = CountOfSlot(settings.chats, _ownSlot);
        for (uint32_t number = 1; number <= kMaxTerminalChatSlots; ++number) {
            const size_t more = CountOfSlot(settings.chats, number);
            if (number != _ownSlot && more > 0 && count + more <= kMaxTerminalChats && TakeSlot(number)) {
                count += more;
            }
        }
        eastl::erase_if(settings.chats, [this](const TerminalRestoredChat& chat) { return !Holds(chat.slot); });
        MakeIdsUnique(settings);
        // A restore would drop what is over the limit, and the next write would then drop it from the file
        if (settings.chats.size() > kMaxTerminalChats) {
            const auto over = settings.chats.begin() + static_cast<std::ptrdiff_t>(kMaxTerminalChats);
            _kept.assign(over, settings.chats.end());
            settings.chats.erase(over, settings.chats.end());
        }
        return settings;
    }

    std::expected<void, String> TerminalChatStore::Write(const TerminalChatsSnapshot& snapshot, Optional<TerminalLauncherKind> picked, uint32_t lockWaitMs) {
        if (_file.Empty()) {
            return {};
        }
        const std::expected<EditorFileLock, String> lock = LockSettings(_file, lockWaitMs);
        if (!lock) {
            return std::unexpected(lock.error());
        }
        // Read here, not by LoadTerminalSettings: the defaults of a file that cannot be read must not be written, and a caller that tries again and
        // again must not log at each try
        const UserFileRead now = ReadUserFile(_file);
        if (now.state == UserFileState::Unreadable) {
            return std::unexpected(Format("'{}' is not saved: {}", _file.View(), now.error));
        }
        TerminalSettings settings = ParseTerminalSettings(now.text);
        if (_unread) {
            _unread = false;
            for (const TerminalRestoredChat& chat : settings.chats) {
                if (Holds(chat.slot)) {
                    _kept.push_back(chat);
                }
            }
        }
        eastl::erase_if(settings.chats, [this](const TerminalRestoredChat& chat) { return Holds(chat.slot); });
        if (_ownSlot != 0) {
            for (const TerminalRestoredChat& chat : snapshot.chats) {
                settings.chats.push_back(chat);
                settings.chats.back().slot = _ownSlot;
            }
        }
        settings.nextChatId = std::max(settings.nextChatId, snapshot.nextChatId);
        for (const TerminalRestoredChat& chat : _kept) {
            settings.nextChatId = std::max(settings.nextChatId, chat.id + 1);
        }
        for (TerminalRestoredChat& chat : _kept) {
            // This run did not know these chats, so it may have given an id of theirs to one of its own
            if (HasId(settings.chats, chat.id)) {
                chat.id = settings.nextChatId++;
            }
            settings.chats.push_back(chat);
        }
        if (picked) {
            settings.launcher = *picked;
        }
        return WriteTerminalSettings(_file, settings);
    }

    bool TerminalChatStore::TakeSlot(uint32_t number) {
        const Path lockFile = _file.Parent() / Format("{}.{}{}", kSlotLockName, number, kLockSuffix);
        std::expected<EditorFileLock, String> lock = EditorFileLock::Acquire(lockFile, 0);
        if (!lock) {
            return false;
        }
        _slots.push_back(Slot{number, std::move(*lock)});
        return true;
    }

    bool TerminalChatStore::Holds(uint32_t number) const {
        return std::any_of(_slots.begin(), _slots.end(), [number](const Slot& slot) { return slot.number == number; });
    }

}  // namespace BECore
