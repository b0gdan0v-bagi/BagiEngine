#pragma once

#include <BECore/Control/JsonMemberMap.h>
#include <BECore/File/Path.h>
#include <BECore/Types/Types.h>
#include <Widgets/EditorLayout/EditorFileLock.h>
#include <Widgets/Terminal/TerminalChats.h>
#include <Widgets/Terminal/TerminalLaunchers.h>
#include <expected>

namespace BECore {

    /// The Terminal's remembered choices and its chats, in the editor's user folder
    inline constexpr StringView kTerminalSettingsFile = "terminal.json";

    /// How many running editors can have remembered chats at once
    inline constexpr uint32_t kMaxTerminalChatSlots = 16;

    struct TerminalSettings {
        /// The last launcher the person chose in the New chat dialog, and what the Todo card's Start agent opens
        TerminalLauncherKind launcher = TerminalLauncherKind::Shell;
        /// The chats of the last run, which come back as windows that have not begun
        Vector<TerminalRestoredChat> chats;
        /// The id the next chat would get (`TerminalChats::Snapshot`), so an id that was used is not used again
        TerminalChatId nextChatId = 1;
        /// Keys of the file this build does not know, written back with it
        JsonMemberMap extra;
        /// The file existed and could not be read; the first write moves it to `terminal.json.bad` instead of replacing it
        bool unreadable = false;
    };

    /// Reads the text of `terminal.json`: `launcher` is a key of `GetTerminalLauncherKey`, `chats` a list of `{id, kind, title, slot}` and `nextChatId` a
    /// number. Anything else (bad JSON, no object, an unknown or wrong-typed key) is the default; a chat entry of the wrong type is dropped alone, a title
    /// is cleaned and cut (`CleanTerminalChatTitle`), and a missing or wrong `slot` is the first
    [[nodiscard]] TerminalSettings ParseTerminalSettings(StringView text);

    /// The settings of @p file; the defaults when there is no file, @p file is empty or its text is bad (an unreadable file is one warning). Never writes
    [[nodiscard]] TerminalSettings LoadTerminalSettings(const Path& file);

    /// Writes @p settings to @p file atomically with the unknown keys back; the error is a sentence for the log. A moved-aside unreadable file clears
    /// `settings.unreadable`, so a later write does not move the person's new file over `.bad`
    [[nodiscard]] std::expected<void, String> WriteTerminalSettings(const Path& file, TerminalSettings& settings);

    /**
     * @brief `terminal.json` as one running editor has it: which of its chats are this editor's, and a write that leaves the others alone
     *
     * Every entry of `chats` has the `slot` of the editor that has it, and a running editor holds the lock file of each slot it has, until this object
     * is destroyed. So the next one can tell the chats of a running editor, which it must neither bring back nor drop, from those of an ended one.
     */
    class TerminalChatStore {
    public:
        /**
         * @brief Reads @p file and takes the slots: the lowest free one as its own, and each other free one whose chats still fit in
         * `kMaxTerminalChats`
         *
         * `chats` of the result are those of the slots held, each id once, and `nextChatId` is above them. An empty @p file gives the defaults. With
         * no slot left there are no chats, and this editor's are not remembered either. Writes nothing to @p file. Once per object.
         */
        [[nodiscard]] TerminalSettings Open(Path file);

        /// Under `<file>.lock`, on the file as it is then: the entries of the slots not held stay, and @p snapshot, under this editor's own slot,
        /// replaces those of the held ones. @p picked is the launcher chosen here since the last write, none keeps the file's. Nothing with no file
        [[nodiscard]] std::expected<void, String> Write(const TerminalChatsSnapshot& snapshot, Optional<TerminalLauncherKind> picked);

    private:
        struct Slot {
            uint32_t number = 0;
            EditorFileLock lock;
        };

        [[nodiscard]] bool TakeSlot(uint32_t number);
        [[nodiscard]] bool Holds(uint32_t number) const;

        Path _file;
        /// Where this editor's chats are written, 0 when every slot was taken
        uint32_t _ownSlot = 0;
        Vector<Slot> _slots;
    };

}  // namespace BECore
