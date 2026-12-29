#pragma once

#include <BECore/Control/JsonMemberMap.h>
#include <BECore/File/Path.h>
#include <BECore/Types/Types.h>
#include <BECore/UI/UIPreview.h>
#include <Widgets/EditorLayout/EditorLayoutKind.h>
#include <Widgets/EditorLayout/EditorUserFile.h>
#include <Widgets/EditorLayout/HotkeyMap.h>
#include <Widgets/EditorLayout/UserFile.h>
#include <Widgets/Viewport/ViewportInput.h>
#include <cstdint>

namespace BECore {

    inline constexpr float kDefaultFontScale = 1.0f;
    inline constexpr float kMinFontScale = 0.75f;
    inline constexpr float kMaxFontScale = 2.0f;
    inline constexpr int32_t kDefaultViewportGridStep = 32;
    inline constexpr int32_t kMinViewportGridStep = 4;
    inline constexpr int32_t kMaxViewportGridStep = 256;
    /// Byte limits of the command template that opens a file and of the Console's saved commands
    inline constexpr size_t kMaxExternalEditorLength = 512;
    inline constexpr size_t kMaxConsoleHistory = 64;
    inline constexpr size_t kMaxConsoleCommandLength = 1024;
    /// The content files the Asset Browser remembers as chosen last, and the byte limit of one of their paths
    inline constexpr size_t kStoredRecentFiles = 8;
    inline constexpr size_t kMaxRecentPathLength = 1024;

    /// The per-user preferences of the editor
    struct EditorPreferences {
        float fontScale = kDefaultFontScale;
        bool viewportGrid = false;
        int32_t viewportGridStep = kDefaultViewportGridStep;
        /// The viewport's size, rotation, safe area and overlays: the user's choice, kept between runs (never part of a scene). One object in the file; the
        /// device is stored by name, and a name this build lacks gives the Free shape, never another device
        PreviewSettings viewportPreview;
        /// Whether a press in the viewport goes to the game (Play) or to the editor (Edit); stored as "play" or "edit". A file without the key (an older
        /// build) or with another text reads Play
        ViewportInputMode viewportInputMode = ViewportInputMode::Play;
        /// The program that opens a file from the Console: a template such as `code -g {file}:{line}`; empty means the system opener, as does a wrong type
        String externalEditor;
        /// The commands typed in the Console, oldest first; a wrong type reads empty
        Vector<String> consoleHistory;
        /// The virtual paths of the content files chosen last in the Asset Browser, newest first. A path this content does not list is kept; a wrong type
        /// reads empty
        Vector<String> recentFiles;
        /// Start the editor's MCP server when an editor run starts (the MCP panel's Start MCP does it by hand); a wrong type reads false
        bool autostartMcp = false;
        /// Keep what agents change without asking (`Feedback/CLAUDE.md`, "Agent changes"): the person's consent, which no agent gives; a wrong type reads false
        bool keepAgentChanges = false;
        /// The layout of the editor's windows; stored as "auto", "desktop" or "phone". A file without the key or with another text reads Auto, with a warning
        /// but for "chat", which an older build wrote (`TakeLegacyChatLayout`)
        EditorLayoutChoice layout = EditorLayoutChoice::Auto;

        [[nodiscard]] bool operator==(const EditorPreferences& other) const = default;
    };

    /// @p preferences with fontScale, viewportGridStep and the custom preview sides brought into their ranges, a preview device index
    /// this build lacks turned into none, externalEditor cut to its limit, the history cleaned (empty and too long entries dropped,
    /// the newest kMaxConsoleHistory kept) and the recent files the same (the first kStoredRecentFiles kept)
    [[nodiscard]] EditorPreferences ClampPreferences(EditorPreferences preferences);

    /// Appends @p command to the history; an equal one is moved to the end, the oldest go over the limit. An empty or too long command is not kept.
    void AddConsoleHistory(EditorPreferences& preferences, StringView command);

    /// Names of the user files in the editor folder
    inline constexpr StringView kPreferencesFileName = "preferences.json";
    inline constexpr StringView kHotkeysFileName = "hotkeys.json";
    /// Name of the environment variable that moves the editor folder (tests, CI)
    inline constexpr const char* kEditorDirectoryEnvironmentVariable = "BAGI_EDITOR_DIR";

    /**
     * The folder of the editor files of this run, the first of:
     * - the environment variable BAGI_EDITOR_DIR, when it is set and not empty;
     * - behind a main window no person sees (IMainWindow::IsUnattended), a folder of the run's own under the system temp folder: made at the
     *   first call, empty then, the same for every later call, so the run neither reads nor writes the person's files;
     * - else the person's folder: in a browser editor page the one the page keeps (WebEditorFilesDirectory()), otherwise SDL_GetPrefPath
     *   of the engine's organization and "Editor".
     *
     * Empty, so nothing is stored, when the run's folder cannot be made (the person's is never the substitute) or SDL gives no folder.
     * Main thread only.
     */
    [[nodiscard]] Path EditorUserDirectory();

    /// Removes the run's own folder with everything in it and forgets it. Only a folder EditorUserDirectory() made is removed, never the one of
    /// BAGI_EDITOR_DIR or the person's; a failure is a warning. Call it after the last widget that stores into the folder is gone.
    void RemoveEditorRunDirectory();

    /// For tests: @p directory stands for the person's folder instead of SDL's answer; an empty one gives SDL's answer back
    void SetEditorPersonDirectory(Path directory);

    /**
     * @brief The preferences and the hotkeys of the editor, stored per user, never in the repository.
     *
     * Two JSON files in one folder (`preferences.json`, `hotkeys.json`, both with `"version": 1`). Needs no ImGui context and no engine services.
     *
     * Load never throws, asserts or writes. A missing file gives the defaults silently. A file that does not parse, or a value of the wrong type, gives the default
     * for that field and one warning; the file stays until the user changes something, and a save over a file that does not parse first moves it to a
     * free `.bad` name. Unknown keys are kept and written back, so the file of a newer
     * build survives. `hotkeys.json` holds only the commands whose chord differs from the command table (`""`: unbound), so a changed default reaches users who never rebound; an entry of an unknown
     * command is kept, not applied, and one with a bad chord, for a fixed command or in conflict is dropped with a warning.
     *
     * A file that cannot be read now (UserFileState) is never replaced: a save is refused. Such a refused save, and a file not read at Load, stay pending, and
     * Retry, which the owner calls every frame, tries them again: a change made meanwhile is put on what the file holds, and a file not read at Load is then
     * read into this instance.
     *
     * Every running editor saves the same two files (EditorSharedFile): over a file another one changed, a save puts only what this instance changed since its last
     * one (each preference, member of `viewportPreview` and hotkey binding on its own; added or moved items of the two lists). The values here stay this
     * instance's own; the next start reads the union.
     *
     * Save writes atomically (`WriteFileAtomically`, `File/File.h`). On failure it keeps the old file, logs the error and returns false; the text is in
     * GetLastSaveError(). With an empty directory it returns false with that text and logs nothing: whoever found no folder has said so.
     */
    class EditorSettings {
    public:
        explicit EditorSettings(Path directory);

        /// Reads both files (see above)
        void Load(UserFileRetry::Clock::time_point now = UserFileRetry::Clock::now());

        /// @p lockWaitMs: how long another editor's hold of the file is waited out (`EditorFileLock`)
        bool SavePreferences(UserFileRetry::Clock::time_point now = UserFileRetry::Clock::now(), uint32_t lockWaitMs = kEditorFileLockWaitMs);
        bool SaveHotkeys(UserFileRetry::Clock::time_point now = UserFileRetry::Clock::now(), uint32_t lockWaitMs = kEditorFileLockWaitMs);

        /// Call every frame: tries again what is pending once due (see above) and tells the person of it once. True when a file not read before was read
        /// into this instance now, so whoever shows the values takes them again
        [[nodiscard]] bool Retry(UserFileRetry::Clock::time_point now);

        /// One last try before the editor closes; what cannot be written is lost with a log line
        void Flush();

        /// True once after a Load that read the layout `"chat"` of an older build (read as Auto, no warning); the caller saves the preferences. Not a
        /// preference: it is never written back
        [[nodiscard]] bool TakeLegacyChatLayout();

        [[nodiscard]] const EditorPreferences& GetPreferences() const {
            return _preferences;
        }
        /// Takes @p preferences clamped into their ranges; does not save
        void SetPreferences(const EditorPreferences& preferences);

        [[nodiscard]] HotkeyMap& GetHotkeys() {
            return _hotkeys;
        }
        [[nodiscard]] const HotkeyMap& GetHotkeys() const {
            return _hotkeys;
        }

        /// The error of the last Save call, empty when it succeeded
        [[nodiscard]] const String& GetLastSaveError() const {
            return _lastSaveError;
        }
        [[nodiscard]] const Path& GetDirectory() const {
            return _directory;
        }

    private:
        /// One of the two files and what is left to do with it
        struct StoredFile {
            StringView name;
            EditorSharedFile shared;
            bool unread = false;   // not read since Load, so this instance lacks what it holds
            bool refused = false;  // the last save of it was refused, so it lacks what this instance holds
        };

        /// Reads the file into this instance; one that cannot be read leaves the values as they are
        UserFileState ReadPreferences();
        UserFileState ReadHotkeys();
        void ResetPreferences();
        void ResetHotkeys();
        /// The content of each file as this state builds it
        [[nodiscard]] JsonMemberMap BuildPreferences() const;
        [[nodiscard]] JsonMemberMap BuildHotkeys() const;
        [[nodiscard]] JsonMemberMap Build(const StoredFile& file) const;
        bool Save(StoredFile& file, const JsonMemberMap& content, Span<const EditorMergeRule> rules, UserFileRetry::Clock::time_point now, uint32_t lockWaitMs);
        /// The pending work of one file; true when it was read into this instance
        bool RetryFile(StoredFile& file, UserFileRetry::Clock::time_point now);
        /// Ends the trouble once neither file has anything pending
        void SettleRetry();

        Path _directory;
        EditorPreferences _preferences;
        HotkeyMap _hotkeys;
        String _lastSaveError;

        // Members of the files that this build does not read, written back on save
        JsonMemberMap _extraPreferences;
        JsonMemberMap _extraViewportPreview;  // members of the "viewportPreview" object that this build does not read
        JsonMemberMap _extraHotkeys;
        JsonMemberMap _unknownBindings;
        StoredFile _preferencesFile{kPreferencesFileName, {}};
        StoredFile _hotkeysFile{kHotkeysFileName, {}};
        UserFileRetry _retry;
        bool _legacyChatLayout = false;
    };

}  // namespace BECore
