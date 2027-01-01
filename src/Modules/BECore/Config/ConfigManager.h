#pragma once

#include <BECore/Config/XmlDocument.h>
#include <BECore/File/Path.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/FileWatcher.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/PoolString/PoolStringMap.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Reflection/BinaryContent.h>
#include <BECore/Reflection/IDeserializer.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <TaskSystem/Task.h>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <expected>

namespace BECore {

    class ContentRootRegistry;
    struct ContentRoot;
    struct ContentRootDocument;

    /// The bare command-line flag that makes the findings of a config load errors (ConfigManager::GetDiagnostics) and its layout strict (IsStrictLayout)
    inline constexpr StringView kStrictConfigFlag = "--strict-config";

    /**
     * @brief FileSystem::WriteTarget() of @p file for a save that keeps the layout of the file: the first write into a content overlay copies the file there
     *
     * A copy that fails is a warning, and the save then writes the file anew.
     */
    [[nodiscard]] Path PrepareConfigWrite(const FileSystem& fileSystem, const Path& file);

    /// Whether the file at @p relativePath (from a layer's root, `/` separators) is a node file, which takes its stem only when no config has it
    [[nodiscard]] bool IsNodeFilePath(StringView relativePath);

    /// How the file of a loaded config stands against the text its cached document reflects
    CORE_ENUM(ConfigDiskState, uint8_t, Same, Changed, Gone, Unreadable)

    /**
     * @brief Loads and caches every XML and every cooked `.bin` config of the `config` mount layers by file stem
     *
     * Reached through CoreManager::GetConfigManager(). Every accessor asserts that Initialize() ran. Layering and the
     * editor calls: `Config/CLAUDE.md`. A file made while StartWatching() is on is loaded too.
     *
     * A node file (IsNodeFilePath) is a config too, but a name looked up is meant for a config: it yields its stem to any file
     * that is not a node file, whatever the layers of the two.
     *
     * A `.bin` is a stamped binary document (`CheckContentStamp`), read through CreateDeserializer() only. What is XML-only for it:
     * GetConfig() (an invalid node), SaveConfig(), SaveConfigOverDisk(), SaveConfigText(), ReloadConfig() and the hot reload of a changed file.
     */
    class ConfigManager {
    public:
        ConfigManager() = default;

        /// Scans and resolves through @p fileSystem instead of CoreManager's, so a test can give a manager folders of its own; it must outlive the manager
        explicit ConfigManager(const FileSystem& fileSystem) : _fileSystem(&fileSystem) {}
        ~ConfigManager() = default;

        ConfigManager(const ConfigManager&) = delete;
        ConfigManager& operator=(const ConfigManager&) = delete;
        ConfigManager(ConfigManager&&) = delete;
        ConfigManager& operator=(ConfigManager&&) = delete;

        /**
         * @brief Scans every layer for `.xml` and `.bin` files, loads them in parallel and blocks until done; a second call is a no-op
         *
         * Node files and the other configs are counted apart. Within one kind the upper layer wins whatever the extension, and a stem
         * that has both a `.xml` and a `.bin` in one layer is one `LOG_ERROR` naming both files and no layer's file of that kind is
         * used, because a lower layer's file under an error would be a stale config nobody notices. A node file is then added for a
         * stem that no config has, a config in that error included. A `.bin` that is unreadable, damaged, unstamped or stamped for
         * another layout is one `LOG_ERROR` and the config is absent, like an XML that does not parse.
         */
        void Initialize();

        /**
         * @brief Adds the documents of the content roots of @p roots as configs named `<root name>/<type folder>/<document name>`
         *
         * Call it after Initialize(); a root that was added before is skipped, so a second call is a no-op. The documents are what
         * `ListContentRootDocuments` resolves over this manager's file system: a source document is an XML config as any other
         * (GetConfig() gives its `<asset>` element, SaveConfig() writes into the content overlay), a cooked one a read-only `.bin`
         * config of the stamp of its folder's type. A refusal of the listing, of a cooked file or of a source that does not parse, and a
         * name that an earlier config holds, is one `LOG_ERROR` and the document is absent. Initialize() does not call it, so a game and
         * a release pay nothing; the Config Editor does. While StartWatching() is on, before or after this call, the root's mount is
         * watched and a loaded source document that changed on disk is read again.
         */
        void LoadContentRoots(const ContentRootRegistry& roots);

        /// LoadContentRoots of the registry of the process (ContentRootRegistry::GetInstance)
        void LoadContentRoots();

        /// The mount points of the roots LoadContentRoots has added: a config of this manager lies on one of them or on `config`
        const Vector<PoolString>& GetContentMounts() const {
            return _contentMounts;
        }

        /// The root of a loaded XML config by name (file stem), or an invalid node when the name is unknown or the config is a `.bin`
        XmlNode GetConfig(PoolString name) const;

        /// The StringView overloads avoid interning the name
        XmlNode GetConfig(StringView name) const;

        /**
         * @brief The diagnostics mode of every read of a config: Warn, or Error when the command line has `--strict-config`
         *
         * Read at each call, so nothing depends on the order of start-up. A reader of a config that does not come through
         * CreateDeserializer (OpenDeserializer, a scene's own XmlDeserializer) sets it on its deserializer itself.
         */
        static DiagnosticsMode GetDiagnostics();

        /// Whether a read of a config is of strict layout (IDeserializer::SetStrictLayout): with `--strict-config` only. Read and set like GetDiagnostics
        static bool IsStrictLayout();

        /**
         * @brief Get an IDeserializer positioned at the root of a loaded config
         *
         * The one way to read a named config through the reflection: the caller does not pick XmlDeserializer itself.
         * The deserializer has the diagnostics mode of GetDiagnostics() and the layout of IsStrictLayout(); the caller ends the read with FinishLoad().
         * The deserializer reads the cached document, so it must not outlive a ReloadConfig of that config.
         *
         * For a `.bin` it is a `BinaryDeserializer` over the content the entry owns (`LoadFromContent`): the file is read once and
         * never replaced or moved, so the reader is valid as long as the manager lives. A `PoolString` it reads is the entry the
         * cooked file's pool section adopted. A binary document reports no findings, so the caller's `SetDiagnostics` has no effect on it.
         * @return The deserializer, or nullptr if the config is unknown
         */
        UniquePtr<IDeserializer> CreateDeserializer(PoolString name) const;

        /// As above, without interning the name
        UniquePtr<IDeserializer> CreateDeserializer(StringView name) const;

        bool HasConfig(PoolString name) const;
        bool HasConfig(StringView name) const;

        /// True when the config is loaded from a `.bin`; false for an XML config and for an unknown name
        bool IsBinaryConfig(PoolString name) const;
        bool IsBinaryConfig(StringView name) const;

        size_t GetConfigCount() const;

        /// Sorted by name
        Vector<PoolString> GetAllConfigNames() const;

        /// The file system the manager reads from: CoreManager's, or the one a test gave it
        const FileSystem& GetFileSystem() const;

        /// The file the config was loaded from (the layer that won), or an empty path when the name is unknown
        Path GetConfigFilePath(PoolString name) const;

        /**
         * @brief Whether the file of the config @p name still holds what its cached document reflects, watched or not; the answer to why SaveConfig refused
         *
         * The file is the one the document was read from and, under a content overlay, also the copy a save would replace. `Same` too for an unknown name
         * and a `.bin` config, which no save writes.
         */
        [[nodiscard]] ConfigDiskState GetConfigDiskState(PoolString name) const;

        /**
         * @brief Writes the cached document back to the file it was loaded from, then emits ConfigEvents::ConfigChangedEvent
         *
         * False, one `LOG_ERROR` and nothing written for a file whose state is `Changed` (the document is stale: ReloadConfig, or SaveConfigOverDisk), for a
         * `Gone` one the first time (the save after a refused or failed one writes it anew), for an unknown or a read-only `.bin` config and for a failed write.
         */
        bool SaveConfig(PoolString name);

        /**
         * @brief The comparison SaveConfig starts with, for a caller that has to know before it changes the document
         *
         * The state the save is refused for, logged and counted as a refusal (so a second call lets a `Gone` file through), or nothing when the write would
         * be tried.
         */
        [[nodiscard]] Optional<ConfigDiskState> CheckSave(PoolString name);

        /// SaveConfig that writes whatever the file holds now: for a caller whose user chose to drop the change on disk
        bool SaveConfigOverDisk(PoolString name);

        /**
         * @brief SaveConfig for a caller that wrote the file's text itself: the file gets @p text byte for byte (into the content overlay, when there is one)
         *
         * The file is not compared with the document: the caller patched a text it has just read, or compares the bytes itself.
         * The cached document becomes the parse of @p text and ConfigEvents::ConfigChangedEvent is emitted with the cause `Saved`. False, one `LOG_ERROR` and nothing changed for an unknown or a
         * `.bin` config, a text that does not parse and a failed write.
         */
        bool SaveConfigText(PoolString name, StringView text);

        /**
         * @brief Makes the config @p name, which has none yet: `config/<name>.xml` of the top layer gets @p text byte for byte
         *
         * For the first save of a file a product does not ship. Emits ConfigEvents::ConfigChangedEvent with the cause `Saved`. False, one `LOG_ERROR` and nothing written for a
         * loaded name, a `.xml` or `.bin` of the name in a layer (one that did not load is never overwritten), a text that does not parse and a failed write.
         */
        bool CreateConfig(PoolString name, StringView text);

        /**
         * @brief CreateConfig for a document of a content root: `<mount>/<folder>/<type folder>/<id><suffix>` of the top layer of the root's mount gets
         *        @p text, and the config `<root>/<type folder>/<id>` holds it
         *
         * Emits ConfigEvents::ConfigChangedEvent with the cause `Added`. False, one `LOG_ERROR` and nothing written for a loaded name, a document of
         * either form in a layer, a text that does not parse, a failed write and an @p id the mount would list under another spelling.
         */
        bool CreateContentDocument(const ContentRoot& root, size_t typeIndex, StringView id, StringView text);

        /// The virtual path of the file of a content root's document, or empty for any other config and an unknown name
        StringView GetContentDocumentPath(PoolString name) const;

        /// Replaces the cached document with the file's current content (under a content overlay the copy there, once there is one) and emits ConfigEvents::ConfigChangedEvent; an XmlNode taken before
        /// is stale after it. A `.bin` config is not reloaded: false, one `LOG_ERROR`
        bool ReloadConfig(PoolString name);

        /**
         * @brief For who wrote or removed the config file at @p virtualPath (`config/...`) and cannot wait for the watch
         *
         * Its config is read again or loaded, by the layer that wins now; when no file of it is left, the config is dropped. Each emits
         * ConfigEvents::ConfigChangedEvent. The path of a loaded content root document reloads it; a removed one stays loaded.
         * Any other path, and one that is no `.xml` or `.bin`, does nothing. Main thread
         */
        void TakeInFile(StringView virtualPath);

        /// Emits ConfigEvents::ConfigChangedEvent for a caller that changed the cached document in place
        void NotifyConfigChanged(PoolString name) const;

        /**
         * @brief Reloads a config whose file changed on disk and loads a new one (needs a running FileWatcher; `Config/CLAUDE.md`, "Hot reload")
         *
         * Watches the `config` mount point until StopWatching() or the destruction. A file whose text is the one the manager last read or wrote
         * (its own SaveConfig, a second post of one save) changes nothing. A changed `.bin` is ignored (a `LOG_DEBUG`, no event, no failure).
         * A new `.xml` or `.bin` whose stem is not loaded is chosen as Initialize() chooses and loaded.
         *
         * The mounts of the content roots (GetContentMounts) are watched too, also those LoadContentRoots adds later: only a loaded
         * document is read again there, no new file is loaded.
         *
         * A new config is inserted by the watcher's delivery, on the main thread, into the map the reads walk without a lock: after
         * Initialize() a config is read on the main thread only.
         */
        void StartWatching(FileWatcher& watcher);

        /// Ends the watch of StartWatching(); the FileWatcher may be stopped or destroyed after it
        void StopWatching();

    private:
        struct ConfigEntry {
            IntrusivePtr<XmlDocument> doc;  ///< null for a `.bin`
            Path filePath;
            uint64_t fileHash = 0;  ///< of the file text the document reflects: set at load, at a save (of the bytes written) and at ReloadConfig
            BinaryContent content;  ///< a `.bin`: the validated file, never replaced; a deserializer borrows its `bytes` and `strings` (a `Vector`'s block stays when the entry is moved)
            bool binary = false;
            String contentPath;           ///< The virtual path of a content root's document; empty for a config of the `config` mount
            bool lastSaveFailed = false;  ///< the last save was refused or failed, so a gone file is written anew by the next one
            bool reloadFailed = false;    ///< a change of the watched file could not be used, so its return to the text the document reflects is a change too
        };

        /// The writes of SaveConfig and SaveConfigOverDisk; with @p overDisk the file is not compared first
        bool WriteConfig(PoolString name, bool overDisk);

        /// GetConfigDiskState of @p entry, a loaded XML config; under `_writeMutex`
        ConfigDiskState DiskStateOf(const ConfigEntry& entry) const;

        /// CheckSave of @p entry, the loaded XML config @p name; under `_writeMutex`
        Optional<ConfigDiskState> RefuseSave(PoolString name, ConfigEntry& entry);

        /// The file a reload of a config loaded from @p file reads: the copy in the content overlay when there is one, which is what wins at the next start
        Path PathToRead(const Path& file) const;

        /// An XML or a binary deserializer over @p entry, or nullptr when the entry is null or cannot be read
        static UniquePtr<IDeserializer> MakeDeserializerOf(const ConfigEntry* entry);

        /// The config whose file is @p virtualPath (`config/<relative>`) in the layer that won, or an empty name
        PoolString FindConfigByVirtualPath(StringView virtualPath);

        void OnFileChanged(FileChange& change);

        /// The change of a file of a content root's mount: reloads the loaded document of that path and ignores any other file
        void OnContentFileChanged(FileChange& change);

        /// Reads the loaded config @p name again if its text changed, and tells the listeners or reports the failure
        void ReloadChanged(FileChange& change, PoolString name);

        /// Watches @p mount for OnContentFileChanged; nothing without a watcher and for the `config` mount, which is watched whole
        void WatchContentMount(PoolString mount);

        /// For a changed file that no loaded config owns: loads the config of its stem when there is none
        void LoadNewConfig(FileChange& change);

        /// Tells the watcher's caller and the listeners that the change of @p name could not be used
        static void ReportReloadFailure(FileChange& change, PoolString name, String reason);

        /// Reads the file and replaces the document. With @p skipIfSame a missing file or one with the text already read is not an error and changes nothing.
        /// @p failure, when given, gets the reason of a file that could not be read or parsed (not for a text that is the same)
        bool ReloadFromDisk(PoolString name, bool skipIfSame, String* failure);

        /// The files of one kind, node files or the other configs, of the layers scanned so far
        struct ScannedFiles {
            Vector<Pair<Path, PoolString>> files;  ///< one per stem, the one added last
            HashMap<PoolString, size_t> indexOfStem;
            Vector<PoolString> conflicted;  ///< stems with a `.xml` and a `.bin` in one layer

            void Add(Path path, PoolString name);
            bool IsConflicted(PoolString name) const;
        };

        /// Adds the `.xml` and `.bin` files of the layer @p dir by stem. A stem with both among one kind is logged and added to its `conflicted` instead
        void ScanDirectory(const Path& dir, ScannedFiles& configs, ScannedFiles& nodeFiles) const;

        /// The files to load from @p layers (lowest first), one per stem, by the rules of Initialize()
        Vector<Pair<Path, PoolString>> SelectConfigFiles(const Vector<Path>& layers) const;

        /// Reads @p path and adds it as the config @p name; a name that is loaded stays as it is. The error says why the file cannot be used
        std::expected<void, String> LoadConfigFile(const Path& path, PoolString name);

        Task<void> LoadConfigAsync(Path path, PoolString name);

        /// Adds one document of @p root as the config @p name; false, one `LOG_ERROR`, when it cannot be read or the name is taken
        bool AddContentDocument(const ContentRoot& root, const ContentRootDocument& document, PoolString name);

        const FileSystem* _fileSystem = nullptr;  ///< null: CoreManager's
        FileWatchHandle _watch;
        FileWatcher* _watcher = nullptr;  ///< set between StartWatching() and StopWatching()
        Vector<FileWatchHandle> _contentWatches;
        mutable Mutex _writeMutex{BE_LOCK_SITE("Config write")};
        UnorderedPoolMap<ConfigEntry> _configs;
        Vector<PoolString> _loadedRoots;  ///< Names of the content roots LoadContentRoots has added; under `_writeMutex`
        Vector<PoolString> _contentMounts;
        std::atomic<bool> _initialized{false};
    };

}  // namespace BECore
