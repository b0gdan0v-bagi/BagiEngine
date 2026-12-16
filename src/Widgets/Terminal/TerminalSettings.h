#pragma once

#include <BECore/Control/JsonMemberMap.h>
#include <BECore/File/Path.h>
#include <BECore/Types/Types.h>
#include <Widgets/Terminal/TerminalLaunchers.h>
#include <expected>

namespace BECore {

    /// The Terminal panel's remembered choice, in the editor's user folder
    inline constexpr StringView kTerminalSettingsFile = "terminal.json";

    struct TerminalSettings {
        /// What the "+" starts: the last launcher the person chose from the list
        TerminalLauncherKind launcher = TerminalLauncherKind::Shell;
        /// Keys of the file this build does not know, written back with it
        JsonMemberMap extra;
        /// The file existed and could not be read; the first write moves it to `terminal.json.bad` instead of replacing it
        bool unreadable = false;
    };

    /// Reads the text of `terminal.json`: `launcher` is a key of `GetTerminalLauncherKey`. Anything else (bad JSON, no object, an unknown or wrong-typed key) is the default
    [[nodiscard]] TerminalSettings ParseTerminalSettings(StringView text);

    /// The settings of @p file; the defaults when there is no file, @p file is empty or its text is bad (an unreadable file is one warning). Never writes
    [[nodiscard]] TerminalSettings LoadTerminalSettings(const Path& file);

    /// Writes @p settings to @p file atomically with the unknown keys back; the error is a sentence for the log. A moved-aside unreadable file clears
    /// `settings.unreadable`, so a later write does not move the person's new file over `.bad`
    [[nodiscard]] std::expected<void, String> WriteTerminalSettings(const Path& file, TerminalSettings& settings);

}  // namespace BECore
