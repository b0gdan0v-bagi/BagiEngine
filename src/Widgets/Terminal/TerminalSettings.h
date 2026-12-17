#pragma once

#include <BECore/Control/JsonMemberMap.h>
#include <BECore/File/Path.h>
#include <BECore/Types/Types.h>
#include <Widgets/Terminal/TerminalChats.h>
#include <Widgets/Terminal/TerminalLaunchers.h>
#include <expected>

namespace BECore {

    /// The Terminal's remembered choices and its chats, in the editor's user folder
    inline constexpr StringView kTerminalSettingsFile = "terminal.json";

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

    /// Reads the text of `terminal.json`: `launcher` is a key of `GetTerminalLauncherKey`, `chats` a list of `{id, kind, title}` and `nextChatId` a number.
    /// Anything else (bad JSON, no object, an unknown or wrong-typed key) is the default; a chat entry of the wrong type is dropped alone, and a title is
    /// cleaned and cut (`CleanTerminalChatTitle`)
    [[nodiscard]] TerminalSettings ParseTerminalSettings(StringView text);

    /// The settings of @p file; the defaults when there is no file, @p file is empty or its text is bad (an unreadable file is one warning). Never writes
    [[nodiscard]] TerminalSettings LoadTerminalSettings(const Path& file);

    /// Writes @p settings to @p file atomically with the unknown keys back; the error is a sentence for the log. A moved-aside unreadable file clears
    /// `settings.unreadable`, so a later write does not move the person's new file over `.bad`
    [[nodiscard]] std::expected<void, String> WriteTerminalSettings(const Path& file, TerminalSettings& settings);

}  // namespace BECore
