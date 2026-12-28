#pragma once

#include <BECore/Control/JsonMemberMap.h>
#include <BECore/File/Path.h>
#include <BECore/Types/Types.h>
#include <BECore/UI/UIPreview.h>
#include <Widgets/EditorLayout/EditorLayoutKind.h>
#include <Widgets/EditorLayout/EditorUserFile.h>
#include <Widgets/EditorLayout/HotkeyMap.h>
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
        /// The viewport's size, rotation, safe area and overlays: the user's choice, kept between runs (never part of a scene)
        PreviewSettings viewportPreview;
        /// Whether a press in the viewport goes to the game (Play) or to the editor (Edit); stored as "play" or "edit"
        ViewportInputMode viewportInputMode = ViewportInputMode::Play;
        /// The program that opens a file from the Console: a template such as `code -g {file}:{line}`; empty means the system opener
        String externalEditor;
        /// The commands typed in the Console, oldest first
        Vector<String> consoleHistory;
        /// The virtual paths of the content files chosen last in the Asset Browser, newest first. A path this content does not list is kept
        Vector<String> recentFiles;
        /// Start the editor's MCP server when an editor run starts (the MCP panel's Start MCP does it by hand)
        bool autostartMcp = false;
        /// Keep what agents change without asking (`Feedback/CLAUDE.md`, "Agent changes"): the person's consent, which no agent gives
        bool keepAgentChanges = false;
        /// The layout of the editor's windows; stored as "auto", "desktop" or "phone"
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
     * Two JSON files in one folder (`preferences.json`, `hotkeys.json`, both with `"version": 1`). Needs no ImGui
     * context and no engine services, so a test can drive it with a folder of its own.
     *
     * Load never throws, asserts or writes. A missing file gives the defaults silently. A file that does not parse, or
     * a value of the wrong type, gives the default for that field and one warning in the log; the file stays as it is
     * until the user changes something, and the first save after a file that did not parse moves it to
     * `<name>.json.bad` so the old text is not lost. Keys that this build does not know are kept in memory and written
     * back, so the file of a newer build survives. `hotkeys.json` holds only the commands whose chord differs from the
     * command table (`"commandId": "Ctrl+K"`, or `""` for unbound), so a changed default of a later build reaches
     * users who never rebound the command. An entry of a command this build does not know is not applied but is kept
     * and written back; an entry with a bad chord, for a fixed command, or that conflicts is dropped with a warning.
     *
     * The viewport's preview choice is one object, `viewportPreview`, in `preferences.json`; its device is stored by name, and a
     * name this build lacks gives the Free shape, never another device. `viewportInputMode` is `"play"` or `"edit"`; a file without
     * the key (an older build) or with another text reads Play. `externalEditor` is a string, `consoleHistory` and `recentFiles` arrays of strings;
     * a wrong type gives the empty default. `autostartMcp` and `keepAgentChanges` are bools (a wrong type gives false). `layout` is `"auto"`, `"desktop"` or `"phone"`; a file without the key or with
     * another text reads Auto (with a warning, but for `"chat"`, which an older build wrote: that is TakeLegacyChatLayout).
     *
     * Every running editor saves the same two files (EditorSharedFile). Over a file another one changed since this instance read or wrote it, a save puts
     * only what this instance changed since its last save: each preference, each member of `viewportPreview` and each hotkey binding on its own, and of
     * `consoleHistory` and `recentFiles` the items it added or moved. The values here stay this instance's own; the next start reads the union.
     *
     * Save writes atomically (`WriteFileAtomically`, `File/File.h`). On failure it keeps the old file, logs the error and returns false; the
     * text is in GetLastSaveError(). With an empty directory it returns false with that text and logs nothing: whoever found no folder has
     * said so, and the editor saves at every changed choice.
     */
    class EditorSettings {
    public:
        explicit EditorSettings(Path directory);

        /// Reads both files (see above)
        void Load();

        bool SavePreferences();
        bool SaveHotkeys();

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
        void LoadPreferences();
        void LoadHotkeys();
        /// The content of each file as this state builds it
        [[nodiscard]] JsonMemberMap BuildPreferences() const;
        [[nodiscard]] JsonMemberMap BuildHotkeys() const;
        bool Save(StringView name, EditorSharedFile& file, const JsonMemberMap& content, Span<const EditorMergeRule> rules);

        Path _directory;
        EditorPreferences _preferences;
        HotkeyMap _hotkeys;
        String _lastSaveError;

        // Members of the files that this build does not read, written back on save
        JsonMemberMap _extraPreferences;
        JsonMemberMap _extraViewportPreview;  // members of the "viewportPreview" object that this build does not read
        JsonMemberMap _extraHotkeys;
        JsonMemberMap _unknownBindings;
        EditorSharedFile _preferencesFile;
        EditorSharedFile _hotkeysFile;
        bool _legacyChatLayout = false;
    };

}  // namespace BECore
