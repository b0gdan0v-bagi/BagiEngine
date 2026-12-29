#include "EditorSettings.h"

#include <BECore/Control/ControlParams.h>
#include <BECore/Control/JsonTape.h>
#include <BECore/Control/JsonView.h>
#include <BECore/Control/JsonWriter.h>
#include <BECore/File/File.h>
#include <BECore/FileSystem/EditLayer.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/MainWindow/IMainWindow.h>
#include <BECore/Utils/Environment.h>
#include <SDL3/SDL_filesystem.h>
#include <filesystem>
#include <random>
#include <system_error>

namespace BECore {

    namespace {

        constexpr int kFileVersion = 1;
        constexpr const char* kEditorOrganization = "BagiEngine";
        constexpr const char* kEditorApplication = "Editor";
        /// The start of the name of a run's own folder in the system temp folder; a drawn number follows
        constexpr StringView kRunFolderPrefix = "BagiEditorRun_";
        /// Names drawn before giving up: a taken one is another run's, and several in a row mean the temp folder is not usable
        constexpr int kRunFolderAttempts = 8;

        constexpr StringView kVersionKey = "version";
        constexpr StringView kFontScaleKey = "fontScale";
        constexpr StringView kViewportGridKey = "viewportGrid";
        constexpr StringView kViewportGridStepKey = "viewportGridStep";
        constexpr StringView kBindingsKey = "bindings";
        constexpr StringView kViewportPreviewKey = "viewportPreview";
        constexpr StringView kViewportInputModeKey = "viewportInputMode";
        constexpr StringView kInputModePlayName = "play";
        constexpr StringView kInputModeEditName = "edit";
        constexpr StringView kLayoutKey = "layout";
        constexpr StringView kLayoutAutoName = "auto";
        constexpr StringView kLayoutDesktopName = "desktop";
        constexpr StringView kLayoutPhoneName = "phone";
        // The name of a layout an older build had (the Chat layout, now the Chat workspace)
        constexpr StringView kLayoutChatName = "chat";
        constexpr StringView kExternalEditorKey = "externalEditor";
        constexpr StringView kConsoleHistoryKey = "consoleHistory";
        constexpr StringView kRecentFilesKey = "recentFiles";
        constexpr StringView kAutostartMcpKey = "autostartMcp";
        constexpr StringView kKeepAgentChangesKey = "keepAgentChanges";
        constexpr unsigned char kUtf8ContinuationMask = 0xC0;
        constexpr unsigned char kUtf8ContinuationBits = 0x80;

        // How a save over another editor's text merges; every other member is one value
        constexpr Array<EditorMergeRule, 3> kPreferenceRules = {{
            {kViewportPreviewKey, EditorMergeKind::Object},
            {kConsoleHistoryKey, EditorMergeKind::OldestFirstList, kMaxConsoleHistory},
            {kRecentFilesKey, EditorMergeKind::NewestFirstList, kStoredRecentFiles},
        }};
        constexpr Array<EditorMergeRule, 1> kHotkeyRules = {{{kBindingsKey, EditorMergeKind::Object}}};

        // The one member of the "viewportPreview" object that is not in VisitPreviewMembers: the file names the device, the settings hold its index
        constexpr StringView kPreviewDeviceKey = "device";

        void WarnWrongType(StringView file, StringView key, StringView expected) {
            LOG_WARNING("Editor settings: '{}' in {} is not {}; using the default", key, file, expected);
        }

        // The index of the device called @p name in the table of this build, -1 when there is none
        int32_t FindDeviceByName(StringView name) {
            const auto devices = UIPreview::GetDevices();
            for (size_t i = 0; i < devices.size(); ++i) {
                if (devices[i].name == name) {
                    return static_cast<int32_t>(i);
                }
            }
            return -1;
        }

        // A bool member of @p object: left in @p value when absent, a warning and left when of another type
        void ReadBool(JsonView object, StringView key, bool& value) {
            if (!FindParam(object, key)) {
                return;
            }
            if (const Optional<bool> read = GetParamBool(object, key)) {
                value = *read;
            } else {
                WarnWrongType(kPreferencesFileName, key, "true or false");
            }
        }

        // A side of the custom size: clamped into its range like the grid step
        void ReadSide(JsonView object, StringView key, uint32_t& value) {
            if (!FindParam(object, key)) {
                return;
            }
            if (const Optional<int64_t> read = GetParamInt(object, key)) {
                value = static_cast<uint32_t>(std::clamp<int64_t>(*read, kMinPreviewSide, kMaxPreviewSide));
            } else {
                WarnWrongType(kPreferencesFileName, key, "an integer");
            }
        }

        // An enum member of @p object by name
        template <typename TEnum>
        void ReadEnum(JsonView object, StringView key, TEnum& value) {
            if (!FindParam(object, key)) {
                return;
            }
            const Optional<String> name = GetParamString(object, key);
            const Optional<TEnum> parsed = name ? EnumUtils<TEnum>::Cast(StringView(name->data(), name->size())) : std::nullopt;
            if (parsed) {
                value = *parsed;
            } else {
                WarnWrongType(kPreferencesFileName, key, "a known name");
            }
        }

        // Key and member of every "viewportPreview" member but the device: the read, the write and the known keys all walk this list
        template <typename TPreview, typename TVisitor>
        void VisitPreviewMembers(TPreview& preview, TVisitor&& visit) {
            visit("aspect", preview.shape.aspect);
            visit("custom", preview.shape.custom);
            visit("customWidth", preview.shape.customWidth);
            visit("customHeight", preview.shape.customHeight);
            visit("rotated", preview.shape.rotated);
            visit("safeArea", preview.safeArea);
            visit("overlaySafeArea", preview.overlays.safeArea);
            visit("overlayViewBounds", preview.overlays.viewBounds);
            visit("overlayCanvasBounds", preview.overlays.canvasBounds);
            visit("overlayTouchTargets", preview.overlays.touchTargets);
            visit("overlayRegions", preview.overlays.regions);
            visit("overlayElementRects", preview.overlays.elementRects);
            visit("overlayAnchors", preview.overlays.anchors);
            visit("overlayDesignRect", preview.overlays.designRect);
            visit("overlayFindings", preview.overlays.findings);
        }

        // Reads the "viewportPreview" object into @p preview and gives the members it does not know to @p extra
        void ReadViewportPreview(JsonView object, PreviewSettings& preview, JsonMemberMap& extra) {
            extra.Assign(object, {kPreviewDeviceKey});
            VisitPreviewMembers(preview, [&](StringView key, auto& value) {
                using TValue = std::remove_reference_t<decltype(value)>;
                extra.Erase(key);
                if constexpr (std::is_same_v<TValue, bool>) {
                    ReadBool(object, key, value);
                } else if constexpr (std::is_same_v<TValue, uint32_t>) {
                    ReadSide(object, key, value);
                } else {
                    ReadEnum(object, key, value);
                }
            });
            PreviewShape& shape = preview.shape;

            // The device is stored by name, so a table that changed between builds never gives another device
            if (FindParam(object, kPreviewDeviceKey)) {
                const Optional<String> name = GetParamString(object, kPreviewDeviceKey);
                if (!name) {
                    WarnWrongType(kPreferencesFileName, kPreviewDeviceKey, "a device name");
                } else if (!name->empty()) {
                    shape.device = FindDeviceByName(StringView(name->data(), name->size()));
                    if (shape.device < 0) {
                        LOG_WARNING("Editor settings: the preview device '{}' in {} is not known to this build; using the Free shape", *name, kPreferencesFileName);
                        if (!shape.custom) {
                            shape.aspect = ViewportAspect::Free;
                        }
                        if (preview.safeArea == SafeAreaSimulation::Device) {
                            preview.safeArea = SafeAreaSimulation::None;
                        }
                    }
                }
            }
        }

        // The input mode as it is written in the file: these words are what stored files hold
        StringView InputModeName(ViewportInputMode mode) {
            return mode == ViewportInputMode::Edit ? kInputModeEditName : kInputModePlayName;
        }

        // The input mode of the file: left in @p mode when absent, a warning and left when the text is not one of the two names
        void ReadInputMode(JsonView object, StringView key, ViewportInputMode& mode) {
            if (!FindParam(object, key)) {
                return;
            }
            const Optional<String> name = GetParamString(object, key);
            const StringView text = name ? StringView(name->data(), name->size()) : StringView();
            if (text == kInputModePlayName) {
                mode = ViewportInputMode::Play;
            } else if (text == kInputModeEditName) {
                mode = ViewportInputMode::Edit;
            } else {
                WarnWrongType(kPreferencesFileName, key, "play or edit");
            }
        }

        // The layout choice as it is written in the file
        StringView LayoutChoiceName(EditorLayoutChoice choice) {
            switch (choice) {
                case EditorLayoutChoice::Desktop:
                    return kLayoutDesktopName;
                case EditorLayoutChoice::Phone:
                    return kLayoutPhoneName;
                case EditorLayoutChoice::Auto:
                    break;
            }
            return kLayoutAutoName;
        }

        // The layout choice of the file: left in @p choice when absent, a warning and Auto when the text is not one of the three names. The removed `chat` is Auto with
        // no warning, noted in @p legacyChat
        void ReadLayoutChoice(JsonView object, StringView key, EditorLayoutChoice& choice, bool& legacyChat) {
            if (!FindParam(object, key)) {
                return;
            }
            const Optional<String> name = GetParamString(object, key);
            const StringView text = name ? StringView(name->data(), name->size()) : StringView();
            if (text == kLayoutDesktopName) {
                choice = EditorLayoutChoice::Desktop;
            } else if (text == kLayoutPhoneName) {
                choice = EditorLayoutChoice::Phone;
            } else if (text == kLayoutAutoName) {
                choice = EditorLayoutChoice::Auto;
            } else if (text == kLayoutChatName) {
                choice = EditorLayoutChoice::Auto;
                legacyChat = true;
            } else {
                choice = EditorLayoutChoice::Auto;
                WarnWrongType(kPreferencesFileName, key, "auto, desktop or phone");
            }
        }

        // The string member @p key: left in @p value when absent, a warning and left when of another type
        void ReadString(JsonView object, StringView key, String& value) {
            if (!FindParam(object, key)) {
                return;
            }
            if (Optional<String> read = GetParamString(object, key)) {
                value = std::move(*read);
            } else {
                WarnWrongType(kPreferencesFileName, key, "a text");
            }
        }

        // The array of strings @p key: left in @p value when absent, a warning and left when it is not an array or holds a non-string
        void ReadStringArray(JsonView object, StringView key, Vector<String>& value) {
            const Optional<JsonView> array = FindParam(object, key);
            if (!array) {
                return;
            }
            bool onlyStrings = array->IsArray();
            for (const JsonView item : array->Items()) {
                onlyStrings = onlyStrings && item.IsString();
            }
            if (!onlyStrings) {
                WarnWrongType(kPreferencesFileName, key, "a list of texts");
                return;
            }
            value.clear();
            for (const JsonView item : array->Items()) {
                String text;
                item.ReadText(text);
                value.push_back(std::move(text));
            }
        }

        // Shortens @p text to at most @p limit bytes without cutting a UTF-8 sequence in the middle
        void CutToBytes(String& text, size_t limit) {
            if (text.size() <= limit) {
                return;
            }
            size_t end = limit;
            while (end > 0 && (static_cast<unsigned char>(text[end]) & kUtf8ContinuationMask) == kUtf8ContinuationBits) {
                --end;
            }
            text.resize(end);
        }

        template <typename T>
        void SetValue(JsonMemberMap& map, StringView key, T value) {
            map.SetWith(key, [&](JsonWriter& writer) { writer.Value(value); });
        }

        void SetStrings(JsonMemberMap& map, StringView key, const Vector<String>& strings) {
            map.SetWith(key, [&](JsonWriter& writer) {
                writer.BeginArray();
                for (const String& text : strings) {
                    writer.Value(StringView(text.data(), text.size()));
                }
                writer.EndArray();
            });
        }

        // The "viewportPreview" object: the members this build does not know, then every member it writes
        JsonMemberMap ViewportPreviewMembers(const PreviewSettings& preview, const JsonMemberMap& extra) {
            JsonMemberMap object = extra;
            const PreviewShape& shape = preview.shape;
            const auto devices = UIPreview::GetDevices();
            const bool hasDevice = shape.device >= 0 && static_cast<size_t>(shape.device) < devices.size();
            SetValue(object, kPreviewDeviceKey, hasDevice ? StringView(devices[static_cast<size_t>(shape.device)].name) : StringView());
            VisitPreviewMembers(preview, [&](StringView key, const auto& value) {
                using TValue = std::remove_cvref_t<decltype(value)>;
                if constexpr (std::is_enum_v<TValue>) {
                    SetValue(object, key, EnumUtils<TValue>::ToString(value));
                } else {
                    SetValue(object, key, value);
                }
            });
            return object;
        }

        /// What SetEditorPersonDirectory gave; empty stands for SDL's answer
        Path& PersonDirectoryOverride() {
            static Path directory;
            return directory;
        }

        /// The run's own folder once EditorUserDirectory() made it
        Path& RunDirectory() {
            static Path directory;
            return directory;
        }

        Path PersonDirectory() {
            // SDL's folder of a browser page is in memory; the page names one that a reload brings back
            if (Path page = WebEditorFilesDirectory(); !page.Empty()) {
                return page;
            }
            if (!PersonDirectoryOverride().Empty()) {
                return PersonDirectoryOverride();
            }
            char* prefPath = SDL_GetPrefPath(kEditorOrganization, kEditorApplication);
            if (prefPath == nullptr) {
                LOG_WARNING("Editor settings: no per-user folder: {}", SDL_GetError());
                return {};
            }
            Path directory(prefPath);
            SDL_free(prefPath);
            return directory;
        }

        // The file layer knows no temp folder of the OS, and its CreateDirectories takes an existing folder for a success, while a run must not
        // share its folder: create_directory says whether this call made it
        Path MakeRunDirectory() {
            std::error_code error;
            const std::filesystem::path temp = std::filesystem::temp_directory_path(error);  //-NoStd: the system temp folder, which the file layer has no call for
            if (error) {
                LOG_WARNING("Editor settings: no system temp folder ({}); the editor files of this run are not stored", error.message().c_str());
                return {};
            }
            std::random_device random;
            for (int attempt = 0; attempt < kRunFolderAttempts; ++attempt) {
                const String name = Format("{}{:08x}", kRunFolderPrefix, random());
                const std::filesystem::path folder = temp / name.c_str();  //-NoStd: a folder under the system temp folder
                if (std::filesystem::create_directory(folder, error)) {
                    const auto utf8 = folder.u8string();
                    return Path(StringView(reinterpret_cast<const char*>(utf8.data()), utf8.size()));
                }
                if (error) {
                    break;
                }
            }
            LOG_WARNING("Editor settings: cannot make a folder in the system temp folder ({}); the editor files of this run are not stored", error ? error.message().c_str() : "every name is taken");
            return {};
        }

    }  // namespace

    EditorPreferences ClampPreferences(EditorPreferences preferences) {
        preferences.fontScale = std::clamp(preferences.fontScale, kMinFontScale, kMaxFontScale);
        preferences.viewportGridStep = std::clamp(preferences.viewportGridStep, kMinViewportGridStep, kMaxViewportGridStep);
        PreviewShape& shape = preferences.viewportPreview.shape;
        shape.customWidth = std::clamp(shape.customWidth, kMinPreviewSide, kMaxPreviewSide);
        shape.customHeight = std::clamp(shape.customHeight, kMinPreviewSide, kMaxPreviewSide);
        if (shape.device < 0 || static_cast<size_t>(shape.device) >= UIPreview::GetDevices().size()) {
            shape.device = -1;
        }
        CutToBytes(preferences.externalEditor, kMaxExternalEditorLength);
        Vector<String>& history = preferences.consoleHistory;
        history.erase(eastl::remove_if(history.begin(), history.end(), [](const String& command) { return command.empty() || command.size() > kMaxConsoleCommandLength; }), history.end());
        if (history.size() > kMaxConsoleHistory) {
            history.erase(history.begin(), history.end() - static_cast<ptrdiff_t>(kMaxConsoleHistory));
        }
        Vector<String>& recent = preferences.recentFiles;
        recent.erase(eastl::remove_if(recent.begin(), recent.end(), [](const String& path) { return path.empty() || path.size() > kMaxRecentPathLength; }), recent.end());
        if (recent.size() > kStoredRecentFiles) {
            recent.resize(kStoredRecentFiles);
        }
        return preferences;
    }

    void AddConsoleHistory(EditorPreferences& preferences, StringView command) {
        if (command.empty() || command.size() > kMaxConsoleCommandLength) {
            return;
        }
        Vector<String>& history = preferences.consoleHistory;
        history.erase(eastl::remove_if(history.begin(), history.end(), [command](const String& entry) { return StringView(entry.data(), entry.size()) == command; }), history.end());
        history.push_back(String(command.data(), command.size()));
        if (history.size() > kMaxConsoleHistory) {
            history.erase(history.begin(), history.end() - static_cast<ptrdiff_t>(kMaxConsoleHistory));
        }
    }

    Path EditorUserDirectory() {
        if (const Optional<String> overridden = ReadEnvironmentVariable(kEditorDirectoryEnvironmentVariable)) {
            return Path(overridden->c_str());
        }
        if (const IntrusivePtr<IMainWindow>& window = CoreManager::GetMainWindow(); !window || !window->IsUnattended()) {
            return PersonDirectory();
        }
        Path& run = RunDirectory();
        if (run.Empty()) {
            run = MakeRunDirectory();
            if (!run.Empty()) {
                LOG_INFO("Editor settings: no window is on the screen and {} is not set; the editor files of this run are in '{}'", kEditorDirectoryEnvironmentVariable, run.View());
            }
        }
        return run;
    }

    void RemoveEditorRunDirectory() {
        Path& run = RunDirectory();
        if (run.Empty()) {
            return;
        }
        if (const auto removed = RemoveTree(run); !removed) {
            LOG_WARNING("Editor settings: the folder of this run stays: {}", removed.error());
        }
        run.Clear();
    }

    void SetEditorPersonDirectory(Path directory) {
        PersonDirectoryOverride() = std::move(directory);
    }

    EditorSettings::EditorSettings(Path directory) : _directory(std::move(directory)) {}

    void EditorSettings::SetPreferences(const EditorPreferences& preferences) {
        _preferences = ClampPreferences(preferences);
    }

    void EditorSettings::Load(UserFileRetry::Clock::time_point now) {
        ResetPreferences();
        ResetHotkeys();
        _retry.Succeed();
        _preferencesFile.unread = ReadPreferences() == UserFileState::Unreadable;
        _hotkeysFile.unread = ReadHotkeys() == UserFileState::Unreadable;
        for (StoredFile* const file : {&_preferencesFile, &_hotkeysFile}) {
            file->refused = false;
            file->shared.SetBase(Build(*file));
            if (file->unread) {
                _retry.Fail(file->name, now);
            }
        }
    }

    void EditorSettings::ResetPreferences() {
        _preferences = EditorPreferences{};
        _legacyChatLayout = false;
        _extraPreferences.Clear();
        _extraViewportPreview.Clear();
    }

    UserFileState EditorSettings::ReadPreferences() {
        String fileText;
        JsonTape tape;
        const UserFileState state = _preferencesFile.shared.Read(_directory / kPreferencesFileName, fileText, tape);
        if (state != UserFileState::Text) {
            return state;
        }
        ResetPreferences();
        const JsonView content(tape, 0);
        _extraPreferences.Assign(content, {kVersionKey, kFontScaleKey, kViewportGridKey, kViewportGridStepKey, kViewportPreviewKey, kViewportInputModeKey, kLayoutKey, kExternalEditorKey,
                                           kConsoleHistoryKey, kRecentFilesKey, kAutostartMcpKey, kKeepAgentChangesKey});

        EditorPreferences preferences;
        if (FindParam(content, kFontScaleKey)) {
            if (const Optional<double> scale = GetParamNumber(content, kFontScaleKey)) {
                preferences.fontScale = static_cast<float>(*scale);
            } else {
                WarnWrongType(kPreferencesFileName, kFontScaleKey, "a number");
            }
        }
        ReadBool(content, kViewportGridKey, preferences.viewportGrid);
        if (FindParam(content, kViewportGridStepKey)) {
            if (const Optional<int64_t> step = GetParamInt(content, kViewportGridStepKey)) {
                preferences.viewportGridStep = static_cast<int32_t>(std::clamp<int64_t>(*step, kMinViewportGridStep, kMaxViewportGridStep));
            } else {
                WarnWrongType(kPreferencesFileName, kViewportGridStepKey, "an integer");
            }
        }
        if (const Optional<JsonView> preview = FindParam(content, kViewportPreviewKey)) {
            if (preview->IsObject()) {
                ReadViewportPreview(*preview, preferences.viewportPreview, _extraViewportPreview);
            } else {
                WarnWrongType(kPreferencesFileName, kViewportPreviewKey, "an object");
            }
        }
        ReadInputMode(content, kViewportInputModeKey, preferences.viewportInputMode);
        ReadLayoutChoice(content, kLayoutKey, preferences.layout, _legacyChatLayout);
        ReadString(content, kExternalEditorKey, preferences.externalEditor);
        ReadStringArray(content, kConsoleHistoryKey, preferences.consoleHistory);
        ReadStringArray(content, kRecentFilesKey, preferences.recentFiles);
        ReadBool(content, kAutostartMcpKey, preferences.autostartMcp);
        ReadBool(content, kKeepAgentChangesKey, preferences.keepAgentChanges);
        _preferences = ClampPreferences(preferences);
        return state;
    }

    bool EditorSettings::TakeLegacyChatLayout() {
        const bool taken = _legacyChatLayout;
        _legacyChatLayout = false;
        return taken;
    }

    void EditorSettings::ResetHotkeys() {
        _hotkeys = HotkeyMap();
        _extraHotkeys.Clear();
        _unknownBindings.Clear();
    }

    UserFileState EditorSettings::ReadHotkeys() {
        String fileText;
        JsonTape tape;
        const UserFileState state = _hotkeysFile.shared.Read(_directory / kHotkeysFileName, fileText, tape);
        if (state != UserFileState::Text) {
            return state;
        }
        ResetHotkeys();
        const JsonView content(tape, 0);
        _extraHotkeys.Assign(content, {kVersionKey, kBindingsKey});

        const Optional<JsonView> bindings = FindParam(content, kBindingsKey);
        if (!bindings) {
            return state;
        }
        if (!bindings->IsObject()) {
            WarnWrongType(kHotkeysFileName, kBindingsKey, "an object");
            return state;
        }

        struct Override {
            PoolString id;
            Optional<KeyChord> chord;
        };
        Vector<Override> overrides;
        String id;
        String text;
        for (const JsonMember member : bindings->Members()) {
            member.key.ReadText(id);
            // Of two equal keys the first counts, as for every read of the tape
            if (bindings->Find(StringView(id.data(), id.size()))->Index() != member.value.Index()) {
                continue;
            }
            const PoolString commandId = PoolString::Intern(StringView(id));
            if (!member.value.IsString()) {
                LOG_WARNING("Editor settings: the hotkey of '{}' is not a text; dropped", id);
                continue;
            }
            member.value.ReadText(text);
            const EditorCommand* command = FindEditorCommand(commandId);
            if (command == nullptr) {
                LOG_WARNING("Editor settings: unknown command '{}' in {}; not applied, kept in the file", id, kHotkeysFileName);
                _unknownBindings.Set(StringView(id.data(), id.size()), member.value.Raw());
                continue;
            }
            if (!command->rebindable) {
                LOG_WARNING("Editor settings: the hotkey of '{}' is fixed; dropped", id);
                continue;
            }
            if (text.empty()) {
                overrides.push_back({commandId, std::nullopt});
                continue;
            }
            const Optional<KeyChord> chord = ParseKeyChord(StringView(text.data(), text.size()));
            if (!chord) {
                LOG_WARNING("Editor settings: '{}' is not a chord ({}); dropped", text, id);
                continue;
            }
            overrides.push_back({commandId, chord});
        }

        // Every overridden command lets go of its chord first, so that two commands can swap chords in the file
        for (const Override& entry : overrides) {
            _hotkeys.Unbind(entry.id);
        }
        for (const Override& entry : overrides) {
            if (!entry.chord) {
                continue;
            }
            const AssignResult result = _hotkeys.Assign(entry.id, *entry.chord);
            if (result.status == AssignStatus::Assigned) {
                continue;
            }
            const String chordText = ToString(*entry.chord);
            if (result.status == AssignStatus::Conflict) {
                LOG_WARNING("Editor settings: {} for '{}' is already used by '{}'; dropped", chordText, entry.id.ToStringView(), result.otherCommandId.ToStringView());
            } else {
                LOG_WARNING("Editor settings: {} is not allowed for '{}'; dropped", chordText, entry.id.ToStringView());
            }
            _hotkeys.ResetOne(entry.id);
        }
        return state;
    }

    bool EditorSettings::Save(StoredFile& file, const JsonMemberMap& content, Span<const EditorMergeRule> rules, UserFileRetry::Clock::time_point now, uint32_t lockWaitMs) {
        _lastSaveError.clear();
        if (_directory.Empty()) {
            _lastSaveError = "There is no folder for the editor settings";
            return false;
        }

        const std::expected<void, String> written = file.shared.Write(_directory / file.name, content, content, rules, nullptr, lockWaitMs);
        if (!written) {
            _lastSaveError = written.error();
            // The retries would fill the log with the same line
            if (!file.refused) {
                LOG_ERROR("Editor settings: {}", _lastSaveError);
            }
            file.refused = true;
            _retry.Fail(file.name, now);
            return false;
        }
        file.refused = false;
        SettleRetry();
        return true;
    }

    bool EditorSettings::SavePreferences(UserFileRetry::Clock::time_point now, uint32_t lockWaitMs) {
        return Save(_preferencesFile, BuildPreferences(), {kPreferenceRules.data(), kPreferenceRules.size()}, now, lockWaitMs);
    }

    bool EditorSettings::SaveHotkeys(UserFileRetry::Clock::time_point now, uint32_t lockWaitMs) {
        return Save(_hotkeysFile, BuildHotkeys(), {kHotkeyRules.data(), kHotkeyRules.size()}, now, lockWaitMs);
    }

    bool EditorSettings::Retry(UserFileRetry::Clock::time_point now) {
        bool taken = false;
        if (_retry.IsDue(now)) {
            taken = RetryFile(_preferencesFile, now);
            taken = RetryFile(_hotkeysFile, now) || taken;
            SettleRetry();
        }
        _retry.Update();
        return taken;
    }

    bool EditorSettings::RetryFile(StoredFile& file, UserFileRetry::Clock::time_point now) {
        if (!file.unread && !file.refused) {
            return false;
        }
        // Asked first: a read or a save of a held file would log at every try
        if (ReadUserFile(_directory / file.name).state == UserFileState::Unreadable) {
            _retry.Fail(file.name, now);
            return false;
        }
        const bool preferences = &file == &_preferencesFile;
        // A file nothing was changed for here is not rewritten
        if (file.shared.IsChanged(Build(file)) && !(preferences ? SavePreferences(now, kEditorFileLockRetryWaitMs) : SaveHotkeys(now, kEditorFileLockRetryWaitMs))) {
            return false;
        }
        file.refused = false;
        if (!file.unread) {
            return false;
        }
        const UserFileState state = preferences ? ReadPreferences() : ReadHotkeys();
        if (state == UserFileState::Unreadable) {
            _retry.Fail(file.name, now);
            return false;
        }
        file.unread = false;
        file.shared.SetBase(Build(file));
        return state == UserFileState::Text;
    }

    void EditorSettings::SettleRetry() {
        const auto pending = [](const StoredFile& file) { return file.unread || file.refused; };
        if (!pending(_preferencesFile) && !pending(_hotkeysFile)) {
            _retry.Succeed();
        }
    }

    void EditorSettings::Flush() {
        for (StoredFile* const file : {&_preferencesFile, &_hotkeysFile}) {
            if ((!file->unread && !file->refused) || !file->shared.IsChanged(Build(*file))) {
                continue;
            }
            if (!(file == &_preferencesFile ? SavePreferences() : SaveHotkeys())) {
                LOG_WARNING("Editor settings: the changes of '{}' are lost: {}", file->name, _lastSaveError);
            }
        }
    }

    JsonMemberMap EditorSettings::Build(const StoredFile& file) const {
        return &file == &_preferencesFile ? BuildPreferences() : BuildHotkeys();
    }

    JsonMemberMap EditorSettings::BuildPreferences() const {
        JsonMemberMap content = _extraPreferences;
        SetValue(content, kVersionKey, kFileVersion);
        // The double of the float, the number the file has always held: 1.1f is 1.100000023841858 and reads back as the same float
        SetValue(content, kFontScaleKey, static_cast<double>(_preferences.fontScale));
        SetValue(content, kViewportGridKey, _preferences.viewportGrid);
        SetValue(content, kViewportGridStepKey, _preferences.viewportGridStep);
        const JsonMemberMap preview = ViewportPreviewMembers(_preferences.viewportPreview, _extraViewportPreview);
        content.SetWith(kViewportPreviewKey, [&](JsonWriter& writer) { preview.Write(writer); });
        SetValue(content, kViewportInputModeKey, InputModeName(_preferences.viewportInputMode));
        SetValue(content, kLayoutKey, LayoutChoiceName(_preferences.layout));
        SetValue(content, kExternalEditorKey, StringView(_preferences.externalEditor.data(), _preferences.externalEditor.size()));
        SetStrings(content, kConsoleHistoryKey, _preferences.consoleHistory);
        SetStrings(content, kRecentFilesKey, _preferences.recentFiles);
        SetValue(content, kAutostartMcpKey, _preferences.autostartMcp);
        SetValue(content, kKeepAgentChangesKey, _preferences.keepAgentChanges);
        return content;
    }

    JsonMemberMap EditorSettings::BuildHotkeys() const {
        JsonMemberMap bindings = _unknownBindings;
        for (const EditorCommand& command : GetEditorCommands()) {
            if (!command.rebindable || _hotkeys.IsDefault(command.id)) {
                continue;
            }
            const Optional<KeyChord> chord = _hotkeys.GetChord(command.id);
            const String text = chord ? ToString(*chord) : String();
            SetValue(bindings, command.id.ToStringView(), StringView(text.data(), text.size()));
        }
        JsonMemberMap content = _extraHotkeys;
        SetValue(content, kVersionKey, kFileVersion);
        content.SetWith(kBindingsKey, [&](JsonWriter& writer) { bindings.Write(writer); });
        return content;
    }

}  // namespace BECore
