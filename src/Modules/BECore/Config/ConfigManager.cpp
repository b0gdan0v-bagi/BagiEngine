#include "ConfigManager.h"

#include <BECore/Application/CommandLine.h>
#include <BECore/Cook/ContentRoot.h>
#include <BECore/Cook/ContentRootRead.h>
#include <BECore/File/File.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/MountPoints.h>
#include <BECore/FileSystem/ProjectFolder.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Memory/ScratchArena.h>
#include <BECore/Reflection/BinaryContent.h>
#include <BECore/Reflection/BinaryDeserializer.h>
#include <BECore/Reflection/SchemaHash.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <EASTL/algorithm.h>
#include <EASTL/sort.h>
#include <Events/ConfigEvents.h>
#include <TaskSystem/Awaitables.h>
#include <TaskSystem/TaskGroup.h>
#include <TaskSystem/TaskHandle.h>
#include <TaskSystem/TaskManager.h>

namespace BECore {

    namespace {

        /// The document of @p text, or nothing when it does not load; @p failure, when given, then says why
        IntrusivePtr<XmlDocument> ParseConfigText(StringView text, String* failure = nullptr) {
            // LoadFromString takes any length, while the next load of the file written from it would not
            if (text.size() > ReaderLimits::kMaxXmlDocumentBytes) {
                if (failure != nullptr) {
                    *failure = Format("the file is refused: it is over the {} bytes of an XML document", ReaderLimits::kMaxXmlDocumentBytes);
                }
                return {};
            }
            auto doc = BECore::New<XmlDocument>();
            if (!doc->LoadFromString(text)) {
                if (failure != nullptr) {
                    *failure = doc->GetRefusal().empty() ? String("the file does not parse") : Format("the file is refused: {}", doc->GetRefusal());
                }
                return {};
            }
            return doc;
        }

        uint64_t HashFileText(StringView text) {
            return StringUtils::GetHash(text);
        }

        /// A config file bigger than this is read into a heap `String`: the chunks of a scratch arena stay allocated after the
        /// scope ends, and a pool thread must not keep one the size of the biggest file it ever loaded
        constexpr size_t kMaxScratchConfigBytes = 256 * 1024;

        /// Calls @p use with the text of the file at @p path and returns true, or returns false when the file cannot be read.
        /// The text is valid inside @p use only. No `co_await` may sit between this call and the end of @p use: a scratch scope
        /// ends on the thread that made it, and a coroutine may resume on another
        template <typename Use>
        bool WithConfigText(const Path& path, Use&& use) {
            {
                ScratchScope scratch;
                if (const Optional<StringView> text = XmlDocument::ReadFileInto(path, scratch.GetArena(), kMaxScratchConfigBytes)) {
                    use(*text);
                    return true;
                }
            }
            // A big file, or one that cannot be read (then this fails the same way, at the first check)
            const Optional<String> text = XmlDocument::ReadFileBytes(path);
            if (!text) {
                return false;
            }
            use(StringView{*text});
            return true;
        }

        /// Why WithConfigText gave no text of the file at @p path
        String DescribeUnreadable(const Path& path) {
            if (const Optional<FileInfo> info = GetFileInfo(path.View()); info && info->size > ReaderLimits::kMaxXmlDocumentBytes) {
                return Format("the file is refused: it is over the {} bytes of an XML document", ReaderLimits::kMaxXmlDocumentBytes);
            }
            return String("the file is gone or unreadable");
        }

        /// How the file at @p path stands against a document that reflects the text of @p knownHash
        ConfigDiskState CompareWithFile(const Path& path, uint64_t knownHash) {
            uint64_t hash = 0;
            if (!WithConfigText(path, [&hash](StringView text) { hash = HashFileText(text); })) {
                return GetFileInfo(path.View()).has_value() ? ConfigDiskState::Unreadable : ConfigDiskState::Gone;
            }
            return hash == knownHash ? ConfigDiskState::Same : ConfigDiskState::Changed;
        }

        constexpr StringView kXmlExtension = ".xml";
        constexpr StringView kBinaryExtension = ".bin";
        constexpr StringView kNodeFilesPrefix = "nodes/";

        bool IsBinaryPath(const Path& path) {
            return PathExtension(path.View()) == kBinaryExtension;
        }

        /// The content of the `.bin` at @p path once it is a valid document with a stamp that this program accepts (and, when @p expectedType
        /// is not empty, a stamp of that type), or the reason it is not
        std::expected<BinaryContent, String> LoadCheckedBinary(const Path& path, StringView expectedType = {}) {
            auto content = LoadContentFile(path);
            if (!content) {
                return content;
            }
            BinaryDeserializer reader;
            if (!reader.LoadFromContent(*content)) {
                const auto& errors = reader.GetErrors();
                return std::unexpected(errors.empty() ? String("the file is not a binary document") : errors.front().errorMessage);
            }
            // After the adoption: the stamp is in the entries, which are read after the section, so a file that another layout
            // refuses leaves its type and field names in the pool
            const auto stamp = CheckContentStamp(reader, path.View());
            if (!stamp) {
                return std::unexpected(stamp.error());
            }
            if (!expectedType.empty() && stamp->rootType != expectedType) {
                return std::unexpected(Format("{}: the file holds a {}, its folder holds {}; cook the content again", path.View(), stamp->rootType, expectedType));
            }
            return content;
        }

    }  // namespace

    Path PrepareConfigWrite(const FileSystem& fileSystem, const Path& file) {
        Path target = fileSystem.WriteTarget(file);
        if (target != file && !GetFileInfo(target.View()).has_value()) {
            // The first save into the overlay: SaveToFile lays the text out like the file that is there, so the original is copied first
            if (const auto original = ReadFileBytes(file.View())) {
                if (const auto copied = WriteFileAtomically(target.View(), Span<const uint8_t>(original->data(), original->size())); !copied) {
                    LOG_WARNING("[ConfigManager] Cannot copy {} into the overlay, its layout is not kept: {}", file.View(), copied.error());
                }
            }
        }
        return target;
    }

    bool IsNodeFilePath(StringView relativePath) {
        return relativePath.starts_with(kNodeFilesPrefix);
    }

    const FileSystem& ConfigManager::GetFileSystem() const {
        return _fileSystem != nullptr ? *_fileSystem : CoreManager::GetFileSystem();
    }

    void ConfigManager::Initialize() {
        BE_PROFILE_SCOPE("ConfigManager::Initialize");
        if (_initialized.load(std::memory_order_acquire)) {
            LOG_INFO("[ConfigManager] Already initialized");
            return;
        }

        LOG_INFO("[ConfigManager] Initializing...");

        const auto layers = GetFileSystem().GetMountLayers(MountPoints::config);
        if (layers.empty()) {
            LOG_WARNING("[ConfigManager] Config directory not found, skipping initialization");
            _initialized.store(true, std::memory_order_release);
            return;
        }

        const Vector<Pair<Path, PoolString>> filesToLoad = SelectConfigFiles(layers);

        if (filesToLoad.empty()) {
            LOG_WARNING("[ConfigManager] No config files found in config directory");
            _initialized.store(true, std::memory_order_release);
            return;
        }

        LOG_INFO("[ConfigManager] Found {} config files", filesToLoad.size());

        TaskGroup group;
        for (const auto& [path, name] : filesToLoad) {
            auto handle = TaskManager::GetInstance().Run(LoadConfigAsync(path, name), TaskPriority::Normal, ThreadType::Background, BE_TASK_LABEL("Load config"));
            group.Add(handle);
        }

        group.WaitAll();

        auto loadedCount = _configs.size();
        _initialized.store(true, std::memory_order_release);

        LOG_INFO("[ConfigManager] Loaded {} configs", loadedCount);
    }

    Vector<Pair<Path, PoolString>> ConfigManager::SelectConfigFiles(const Vector<Path>& layers) const {
        ScannedFiles configs;
        ScannedFiles nodeFiles;
        for (const auto& layer : layers) {
            ScanDirectory(layer, configs, nodeFiles);
        }

        // A stem in conflict in any layer is absent, not resolved to another layer's file, and in conflict among the configs it stays closed to a node file
        Vector<Pair<Path, PoolString>> filesToLoad;
        for (auto& nodeFile : nodeFiles.files) {
            const PoolString name = nodeFile.second;
            if (nodeFiles.IsConflicted(name) || configs.IsConflicted(name)) {
                continue;
            }
            if (const auto config = configs.indexOfStem.find(name); config != configs.indexOfStem.end()) {
                LOG_INFO("[ConfigManager] Node file {} yields the name '{}' to {}", nodeFile.first.View(), name.ToStringView(), configs.files[config->second].first.View());
                continue;
            }
            filesToLoad.push_back(eastl::move(nodeFile));
        }
        for (auto& config : configs.files) {
            if (!configs.IsConflicted(config.second)) {
                filesToLoad.push_back(eastl::move(config));
            }
        }
        return filesToLoad;
    }

    XmlNode ConfigManager::GetConfig(PoolString name) const {
        ASSERT(_initialized.load(std::memory_order_acquire));
        auto it = _configs.find(name);
        if (it != _configs.end() && it->second.doc) {
            return it->second.doc->GetRoot();
        }
        return XmlNode();
    }

    namespace {

        UniquePtr<IDeserializer> MakeXmlDeserializer(const XmlDocument& document) {
            const XmlNode root = document.GetRoot();
            if (!root) {
                return nullptr;
            }
            auto deserializer = MakeUnique<XmlDeserializer>();
            deserializer->SetDiagnostics(ConfigManager::GetDiagnostics());
            deserializer->SetStrictLayout(ConfigManager::IsStrictLayout());
            if (!deserializer->LoadFromXmlNode(root, &document.GetLines())) {
                return nullptr;
            }
            return deserializer;
        }

        UniquePtr<IDeserializer> MakeBinaryDeserializer(const BinaryContent& content) {
            auto deserializer = MakeUnique<BinaryDeserializer>();
            if (!deserializer->LoadFromContent(content)) {
                return nullptr;
            }
            return deserializer;
        }

    }  // namespace

    UniquePtr<IDeserializer> ConfigManager::MakeDeserializerOf(const ConfigEntry* entry) {
        if (entry == nullptr) {
            return nullptr;
        }
        if (entry->binary) {
            return MakeBinaryDeserializer(entry->content);
        }
        return entry->doc ? MakeXmlDeserializer(*entry->doc) : nullptr;
    }

    DiagnosticsMode ConfigManager::GetDiagnostics() {
        return CoreManager::GetCommandLine().HasFlag(kStrictConfigFlag) ? DiagnosticsMode::Error : DiagnosticsMode::Warn;
    }

    bool ConfigManager::IsStrictLayout() {
        return CoreManager::GetCommandLine().HasFlag(kStrictConfigFlag);
    }

    UniquePtr<IDeserializer> ConfigManager::CreateDeserializer(PoolString name) const {
        ASSERT(_initialized.load(std::memory_order_acquire));
        const auto it = _configs.find(name);
        return MakeDeserializerOf(it != _configs.end() ? &it->second : nullptr);
    }

    UniquePtr<IDeserializer> ConfigManager::CreateDeserializer(StringView name) const {
        ASSERT(_initialized.load(std::memory_order_acquire));
        const auto it = _configs.Find(name);
        return MakeDeserializerOf(it != _configs.end() ? &it->second : nullptr);
    }

    bool ConfigManager::IsBinaryConfig(PoolString name) const {
        ASSERT(_initialized.load(std::memory_order_acquire));
        const auto it = _configs.find(name);
        return it != _configs.end() && it->second.binary;
    }

    bool ConfigManager::IsBinaryConfig(StringView name) const {
        ASSERT(_initialized.load(std::memory_order_acquire));
        const auto it = _configs.Find(name);
        return it != _configs.end() && it->second.binary;
    }

    bool ConfigManager::HasConfig(PoolString name) const {
        ASSERT(_initialized.load(std::memory_order_acquire));
        return _configs.find(name) != _configs.end();
    }

    XmlNode ConfigManager::GetConfig(StringView name) const {
        ASSERT(_initialized.load(std::memory_order_acquire));
        auto it = _configs.Find(name);
        if (it != _configs.end() && it->second.doc) {
            return it->second.doc->GetRoot();
        }
        return XmlNode();
    }

    bool ConfigManager::HasConfig(StringView name) const {
        ASSERT(_initialized.load(std::memory_order_acquire));
        return _configs.Find(name) != _configs.end();
    }

    size_t ConfigManager::GetConfigCount() const {
        ASSERT(_initialized.load(std::memory_order_acquire));
        return _configs.size();
    }

    Vector<PoolString> ConfigManager::GetAllConfigNames() const {
        ASSERT(_initialized.load(std::memory_order_acquire));
        Vector<PoolString> names;
        names.reserve(_configs.size());
        for (const auto& [name, entry] : _configs) {
            names.push_back(name);
        }
        eastl::sort(names.begin(), names.end(), [](const PoolString& a, const PoolString& b) { return a.ToStringView() < b.ToStringView(); });
        return names;
    }

    Path ConfigManager::GetConfigFilePath(PoolString name) const {
        ASSERT(_initialized.load(std::memory_order_acquire));
        auto it = _configs.find(name);
        if (it != _configs.end()) {
            return it->second.filePath;
        }
        return {};
    }

    Path ConfigManager::PathToRead(const Path& file) const {
        Path target = GetFileSystem().WriteTarget(file);
        return target != file && GetFileInfo(target.View()).has_value() ? target : file;
    }

    ConfigDiskState ConfigManager::DiskStateOf(const ConfigEntry& entry) const {
        // A copy that came into the overlay after the load is the file a save would replace, so it counts before the source
        const Path target = PathToRead(entry.filePath);
        if (target != entry.filePath) {
            if (const ConfigDiskState state = CompareWithFile(target, entry.fileHash); state != ConfigDiskState::Same) {
                return state;
            }
        }
        return CompareWithFile(entry.filePath, entry.fileHash);
    }

    ConfigDiskState ConfigManager::GetConfigDiskState(PoolString name) const {
        BE_PROFILE_SCOPE("ConfigManager::GetConfigDiskState");
        ASSERT(_initialized.load(std::memory_order_acquire));
        LockGuard lock(_writeMutex);
        const auto it = _configs.find(name);
        if (it == _configs.end() || it->second.binary) {
            return ConfigDiskState::Same;
        }
        return DiskStateOf(it->second);
    }

    Optional<ConfigDiskState> ConfigManager::RefuseSave(PoolString name, ConfigEntry& entry) {
        const ConfigDiskState state = DiskStateOf(entry);
        if (state == ConfigDiskState::Changed) {
            LOG_ERROR("[ConfigManager] SaveConfig: {} changed on disk since config '{}' was read, nothing is written", PathToRead(entry.filePath).View(), name.ToStringView());
        } else if (state == ConfigDiskState::Gone && !entry.lastSaveFailed) {
            LOG_ERROR("[ConfigManager] SaveConfig: {} of config '{}' was deleted or moved, nothing is written; the next save writes it anew", entry.filePath.View(), name.ToStringView());
        } else {
            return std::nullopt;
        }
        entry.lastSaveFailed = true;
        return state;
    }

    Optional<ConfigDiskState> ConfigManager::CheckSave(PoolString name) {
        BE_PROFILE_SCOPE("ConfigManager::CheckSave");
        ASSERT(_initialized.load(std::memory_order_acquire));
        LockGuard lock(_writeMutex);
        const auto it = _configs.find(name);
        if (it == _configs.end() || it->second.binary || !it->second.doc) {
            return std::nullopt;
        }
        return RefuseSave(name, it->second);
    }

    bool ConfigManager::SaveConfig(PoolString name) {
        return WriteConfig(name, false);
    }

    bool ConfigManager::SaveConfigOverDisk(PoolString name) {
        return WriteConfig(name, true);
    }

    bool ConfigManager::WriteConfig(PoolString name, bool overDisk) {
        BE_PROFILE_SCOPE("ConfigManager::SaveConfig");
        ASSERT(_initialized.load(std::memory_order_acquire));
        bool ok = false;
        {
            LockGuard lock(_writeMutex);
            auto it = _configs.find(name);
            if (it != _configs.end() && it->second.binary) {
                LOG_ERROR("[ConfigManager] SaveConfig: config '{}' is a binary file and cannot be saved", name.ToStringView());
                return false;
            }
            if (it == _configs.end() || !it->second.doc) {
                LOG_ERROR("[ConfigManager] SaveConfig: config '{}' not found", name.ToStringView());
                return false;
            }
            auto& entry = it->second;
            if (entry.filePath.Empty()) {
                LOG_ERROR("[ConfigManager] SaveConfig: no file path for config '{}'", name.ToStringView());
                return false;
            }
            // Before PrepareConfigWrite, which copies into the overlay
            if (!overDisk && RefuseSave(name, entry)) {
                return false;
            }
            // With a content overlay the file is written into the overlay and the entry follows it: a reload and the watcher read the copy
            const Path target = PrepareConfigWrite(GetFileSystem(), entry.filePath);
            String written;
            ok = entry.doc->SaveToFile(target, &written);
            entry.lastSaveFailed = !ok;
            if (ok) {
                entry.filePath = target;
                // The bytes written and not a read-back: a write of somebody else in between must not pass for this one
                entry.fileHash = HashFileText(written);
                // A failure left standing would make the echo of this save pass for a return of the old text
                entry.reloadFailed = false;
                LOG_INFO("[ConfigManager] Saved config '{}' to {}", name.ToStringView(), entry.filePath.View());
                NoteProjectFileWritten(GetFileSystem(), target);
            } else {
                LOG_ERROR("[ConfigManager] Failed to save config '{}' to {}", name.ToStringView(), target.View());
            }
        }
        if (ok) {
            ConfigEvents::ConfigChangedEvent::Emit(name, ConfigEvents::ConfigChangeCause::Saved);  // the lock is released: a subscriber may call the manager
        }
        return ok;
    }

    bool ConfigManager::SaveConfigText(PoolString name, StringView text) {
        BE_PROFILE_SCOPE("ConfigManager::SaveConfigText");
        ASSERT(_initialized.load(std::memory_order_acquire));
        String failure;
        const IntrusivePtr<XmlDocument> doc = ParseConfigText(text, &failure);
        {
            LockGuard lock(_writeMutex);
            auto it = _configs.find(name);
            if (it == _configs.end() || it->second.binary || !doc) {
                const String reason = it == _configs.end() ? String("is not found") : it->second.binary ? String("is a binary file") : Format("would not load ({})", failure);
                LOG_ERROR("[ConfigManager] SaveConfigText: config '{}' {}, nothing is written", name.ToStringView(), reason);
                return false;
            }
            auto& entry = it->second;
            const Path target = GetFileSystem().WriteTarget(entry.filePath);
            // The entry keeps a link: the watcher and GetConfigFilePath know the config by that path
            if (const auto written = WriteFileAtomicallyThroughLink(target.View(), text); !written) {
                LOG_ERROR("[ConfigManager] Failed to save config '{}' to {}: {}", name.ToStringView(), target.View(), written.error());
                return false;
            }
            entry.doc = doc;
            entry.filePath = target;
            entry.fileHash = HashFileText(text);
            entry.lastSaveFailed = false;
            entry.reloadFailed = false;
            LOG_INFO("[ConfigManager] Saved config '{}' to {}", name.ToStringView(), entry.filePath.View());
            NoteProjectFileWritten(GetFileSystem(), target);
        }
        ConfigEvents::ConfigChangedEvent::Emit(name, ConfigEvents::ConfigChangeCause::Saved);  // the lock is released: a subscriber may call the manager
        return true;
    }

    bool ConfigManager::CreateConfig(PoolString name, StringView text) {
        BE_PROFILE_SCOPE("ConfigManager::CreateConfig");
        ASSERT(_initialized.load(std::memory_order_acquire));
        String failure;
        const IntrusivePtr<XmlDocument> doc = ParseConfigText(text, &failure);
        if (!doc) {
            LOG_ERROR("[ConfigManager] CreateConfig: the text of config '{}' does not load ({}), nothing is written", name.ToStringView(), failure);
            return false;
        }
        const FileSystem& fileSystem = GetFileSystem();
        const String stem = Format("{}/{}", PoolString(MountPoints::config).ToStringView(), name.ToStringView());
        const String xmlPath = Format("{}{}", stem, kXmlExtension);
        {
            LockGuard lock(_writeMutex);
            if (_configs.find(name) != _configs.end() || fileSystem.Exists(xmlPath) || fileSystem.Exists(Format("{}{}", stem, kBinaryExtension))) {
                LOG_ERROR("[ConfigManager] CreateConfig: config '{}' is loaded or has a file already, nothing is written", name.ToStringView());
                return false;
            }
            const Path target = fileSystem.WriteTarget(fileSystem.PathInTopLayer(xmlPath));
            if (const auto written = WriteFileAtomically(target.View(), text); !written) {
                LOG_ERROR("[ConfigManager] Failed to create config '{}' at '{}': {}", name.ToStringView(), target.View(), written.error());
                return false;
            }
            _configs[name] = ConfigEntry{doc, target, HashFileText(text), {}, false};
            LOG_INFO("[ConfigManager] Created config '{}' at {}", name.ToStringView(), target.View());
            NoteProjectFileWritten(fileSystem, target);
        }
        ConfigEvents::ConfigChangedEvent::Emit(name, ConfigEvents::ConfigChangeCause::Saved);  // the lock is released: a subscriber may call the manager
        return true;
    }

    bool ConfigManager::CreateContentDocument(const ContentRoot& root, size_t typeIndex, StringView id, StringView text) {
        BE_PROFILE_SCOPE("ConfigManager::CreateContentDocument");
        ASSERT(_initialized.load(std::memory_order_acquire));
        String failure;
        const IntrusivePtr<XmlDocument> doc = ParseConfigText(text, &failure);
        const String name = Format("{}/{}/{}", root.name, root.types[typeIndex].folder, id);
        if (!doc) {
            LOG_ERROR("[ConfigManager] CreateContentDocument: the text of '{}' does not load ({}), nothing is written", name, failure);
            return false;
        }
        const FileSystem& fileSystem = GetFileSystem();
        const String base = Format("{}/{}/{}/{}", root.mount, root.folder, root.types[typeIndex].folder, id);
        const String xmlPath = Format("{}{}", base, root.suffix);
        PoolString interned;
        {
            LockGuard lock(_writeMutex);
            if (const Optional<PoolString> known = PoolString::Find(name);
                (known && _configs.find(*known) != _configs.end()) || fileSystem.Exists(xmlPath) || fileSystem.Exists(Format("{}{}", base, BinarySuffixOf(root.suffix)))) {
                LOG_ERROR("[ConfigManager] CreateContentDocument: '{}' is loaded or has a file already, nothing is written", name);
                return false;
            }
            const Path top = fileSystem.PathInTopLayer(xmlPath);
            const Path target = top.Empty() ? Path() : fileSystem.WriteTarget(top);
            if (target.Empty() || !WriteFileAtomically(target.View(), text)) {
                LOG_ERROR("[ConfigManager] Failed to create the content document '{}' at '{}'", name, xmlPath);
                return false;
            }
            // A folder spelled in another case than the disk's takes the file and lists it under its own name, which the next start would load
            const ContentRootListing listing = ListContentRootDocuments(fileSystem, root);
            if (eastl::none_of(listing.documents.begin(), listing.documents.end(), [&xmlPath](const ContentRootDocument& document) { return document.virtualPath == xmlPath; })) {
                if (const auto removed = RemoveFile(target.View()); !removed) {
                    LOG_WARNING("[ConfigManager] The new file '{}' was not removed: {}", target.View(), removed.error());
                }
                LOG_ERROR("[ConfigManager] CreateContentDocument: the mount does not list '{}' under this spelling, nothing is written", xmlPath);
                return false;
            }
            interned = PoolString::Intern(name);
            _configs[interned] = ConfigEntry{doc, target, HashFileText(text), {}, false, xmlPath};
            LOG_INFO("[ConfigManager] Created content document '{}' at {}", name, target.View());
            NoteProjectFileWritten(fileSystem, target);
        }
        ConfigEvents::ConfigChangedEvent::Emit(interned, ConfigEvents::ConfigChangeCause::Added);  // the lock is released: a subscriber may call the manager
        return true;
    }

    StringView ConfigManager::GetContentDocumentPath(PoolString name) const {
        ASSERT(_initialized.load(std::memory_order_acquire));
        const auto it = _configs.find(name);
        return it != _configs.end() ? StringView(it->second.contentPath) : StringView();
    }

    bool ConfigManager::ReloadConfig(PoolString name) {
        BE_PROFILE_SCOPE("ConfigManager::ReloadConfig");
        ASSERT(_initialized.load(std::memory_order_acquire));
        const bool reloaded = ReloadFromDisk(name, false, nullptr);
        if (reloaded) {
            ConfigEvents::ConfigChangedEvent::Emit(name, ConfigEvents::ConfigChangeCause::Reloaded);
        }
        return reloaded;
    }

    bool ConfigManager::ReloadFromDisk(PoolString name, bool skipIfSame, String* failure) {
        Path filePath;
        uint64_t knownHash = 0;
        bool failedBefore = false;
        {
            LockGuard lock(_writeMutex);
            auto it = _configs.find(name);
            if (it == _configs.end()) {
                LOG_ERROR("[ConfigManager] ReloadConfig: config '{}' not found", name.ToStringView());
                return false;
            }
            if (it->second.binary) {
                // Hot reload of a cooked file is not built: the bytes of an entry never change, a deserializer may hold them
                if (skipIfSame) {
                    LOG_DEBUG("[ConfigManager] Config '{}': {} changed, binary configs are not reloaded", name.ToStringView(), it->second.filePath.View());
                } else {
                    LOG_ERROR("[ConfigManager] ReloadConfig: config '{}' is a binary file and cannot be reloaded", name.ToStringView());
                }
                return false;
            }
            filePath = PathToRead(it->second.filePath);
            knownHash = it->second.fileHash;
            failedBefore = it->second.reloadFailed;
        }
        const auto markFailed = [this, name](bool failed) {
            LockGuard lock(_writeMutex);
            if (auto it = _configs.find(name); it != _configs.end()) {
                it->second.reloadFailed = failed;
            }
        };

        // One read: the hash tells a rewrite with the same text from a change, the parse follows only for a change
        uint64_t hash = 0;
        bool unchanged = false;
        IntrusivePtr<XmlDocument> newDoc;
        String parseFailure;
        const bool read = WithConfigText(filePath, [&](StringView text) {
            hash = HashFileText(text);
            unchanged = skipIfSame && hash == knownHash;
            if (!unchanged) {
                newDoc = ParseConfigText(text, &parseFailure);
            }
        });
        if (!read) {
            if (failure != nullptr) {
                markFailed(true);
            }
            const String unreadable = DescribeUnreadable(filePath);
            if (failure != nullptr) {
                *failure = Format("{}, the loaded '{}' is kept", unreadable, name.ToStringView());
            }
            if (skipIfSame) {
                LOG_DEBUG("[ConfigManager] Config '{}': {}: {}, keeping the loaded document", name.ToStringView(), filePath.View(), unreadable);
            } else {
                LOG_ERROR("[ConfigManager] ReloadConfig: failed to reload '{}' from {}: {}", name.ToStringView(), filePath.View(), unreadable);
            }
            return false;
        }
        if (unchanged) {
            if (!failedBefore) {
                return false;
            }
            // The document never changed, but a listener that was told of the failure has to hear that the file is it again
            markFailed(false);
            return true;
        }

        if (!newDoc) {
            if (failure != nullptr) {
                markFailed(true);
                *failure = Format("{}, the old '{}' is kept", parseFailure, name.ToStringView());
            }
            LOG_ERROR("[ConfigManager] ReloadConfig: failed to reload '{}' from {}: {}", name.ToStringView(), filePath.View(), parseFailure);
            return false;
        }

        {
            LockGuard lock(_writeMutex);
            auto it = _configs.find(name);
            if (it != _configs.end()) {
                it->second.doc = newDoc;
                it->second.filePath = filePath;
                it->second.fileHash = hash;
                it->second.lastSaveFailed = false;
                it->second.reloadFailed = false;
            }
        }

        LOG_INFO("[ConfigManager] Reloaded config '{}'", name.ToStringView());
        return true;
    }

    void ConfigManager::NotifyConfigChanged(PoolString name) const {
        ConfigEvents::ConfigChangedEvent::Emit(name, ConfigEvents::ConfigChangeCause::Edited);
    }

    void ConfigManager::StartWatching(FileWatcher& watcher) {
        StopWatching();
        _watcher = &watcher;
        _watch = watcher.WatchFolder(PoolString(MountPoints::config).ToStringView(), [this](FileChange& change) { OnFileChanged(change); }, "ConfigManager");
        for (const PoolString mount : _contentMounts) {
            WatchContentMount(mount);
        }
    }

    void ConfigManager::WatchContentMount(PoolString mount) {
        if (_watcher == nullptr || mount == PoolString(MountPoints::config)) {
            return;
        }
        _contentWatches.push_back(_watcher->WatchFolder(mount.ToStringView(), [this](FileChange& change) { OnContentFileChanged(change); }, "ConfigManager"));
    }

    void ConfigManager::StopWatching() {
        _watch.Reset();
        _contentWatches.clear();
        _watcher = nullptr;
    }

    PoolString ConfigManager::FindConfigByVirtualPath(StringView virtualPath) {
        const PoolString mount = MountPoints::config;
        const StringView prefix = mount.ToStringView();
        if (virtualPath.size() <= prefix.size() + 1 || virtualPath.substr(0, prefix.size()) != prefix || virtualPath[prefix.size()] != '/') {
            return {};
        }
        const StringView relativeText = virtualPath.substr(prefix.size() + 1);
        const Path relative(relativeText);
        LockGuard lock(_writeMutex);
        for (const Path& layer : GetFileSystem().GetMountLayers(MountPoints::config)) {
            const Path candidate = (layer / relative).LexicallyNormal();
            for (const auto& [name, entry] : _configs) {
                if (entry.filePath.LexicallyNormal() == candidate) {
                    return name;
                }
            }
        }
        return {};
    }

    void ConfigManager::TakeInFile(StringView virtualPath) {
        const StringView extension = PathExtension(virtualPath);
        if (extension != kXmlExtension && extension != kBinaryExtension) {
            return;
        }
        FileChange change{PoolString::Intern(virtualPath)};
        if (!PathIsUnder(virtualPath, PoolString(MountPoints::config).ToStringView())) {
            OnContentFileChanged(change);
            return;
        }
        const PoolString name = FindConfigByVirtualPath(virtualPath);
        // Loaded from another file than the one that wins now: that one went, or a file above it came
        if (!name.Empty() && GetConfigFilePath(name).LexicallyNormal() != GetFileSystem().ResolvePath(virtualPath).LexicallyNormal()) {
            {
                LockGuard lock(_writeMutex);
                _configs.erase(name);
            }
            LoadNewConfig(change);
            if (!HasConfig(name)) {
                ConfigEvents::ConfigChangedEvent::Emit(name, ConfigEvents::ConfigChangeCause::Reloaded);
            }
            return;
        }
        OnFileChanged(change);
    }

    void ConfigManager::OnFileChanged(FileChange& change) {
        const PoolString name = FindConfigByVirtualPath(change.virtualPath.ToStringView());
        if (name.Empty()) {
            LoadNewConfig(change);
            return;
        }
        ReloadChanged(change, name);
    }

    void ConfigManager::OnContentFileChanged(FileChange& change) {
        const StringView virtualPath = change.virtualPath.ToStringView();
        PoolString name;
        {
            LockGuard lock(_writeMutex);
            for (const auto& [loaded, entry] : _configs) {
                if (StringView(entry.contentPath) == virtualPath) {
                    name = loaded;
                    break;
                }
            }
        }
        if (!name.Empty()) {
            ReloadChanged(change, name);
        }
    }

    void ConfigManager::ReloadChanged(FileChange& change, PoolString name) {
        String failure;
        if (ReloadFromDisk(name, true, &failure)) {
            ConfigEvents::ConfigChangedEvent::Emit(name, ConfigEvents::ConfigChangeCause::Reloaded);
        } else if (!failure.empty()) {
            ReportReloadFailure(change, name, std::move(failure));
        }
    }

    void ConfigManager::LoadNewConfig(FileChange& change) {
        BE_PROFILE_SCOPE("ConfigManager::LoadNewConfig");
        const StringView virtualPath = change.virtualPath.ToStringView();
        const StringView extension = PathExtension(virtualPath);
        if ((extension != kXmlExtension && extension != kBinaryExtension) || GetFileSystem().ResolvePath(virtualPath).Empty()) {
            // A temp file or a backup, or a file that is gone
            LOG_DEBUG("[ConfigManager] {} changed, no loaded config owns it", virtualPath);
            return;
        }
        const PoolString name = PoolString::Intern(PathStem(virtualPath));
        if (const auto loaded = _configs.find(name); loaded != _configs.end()) {
            LOG_INFO("[ConfigManager] {} is not read: config '{}' is loaded from {}, the layers are read again at the next start", virtualPath, name.ToStringView(), loaded->second.filePath.View());
            return;
        }

        // Not always the posted file: an upper layer wins, and a node file yields to a config
        const Vector<Pair<Path, PoolString>> files = SelectConfigFiles(GetFileSystem().GetMountLayers(MountPoints::config));
        const auto chosen = eastl::find_if(files.begin(), files.end(), [name](const auto& file) { return file.second == name; });
        const bool found = chosen != files.end();
        const std::expected<void, String> loaded =
            found ? LoadConfigFile(chosen->first, name) : std::unexpected(String("no file of this name can be taken: a .xml beside a .bin, or a layer that cannot be listed"));
        if (!loaded) {
            LOG_ERROR("[ConfigManager] Failed to load the new config '{}' from {}: {}", name.ToStringView(), found ? chosen->first.View() : virtualPath, loaded.error());
            ReportReloadFailure(change, name, Format("'{}' is not loaded: {}", name.ToStringView(), loaded.error()));
            return;
        }
        LOG_INFO("[ConfigManager] Loaded the new config '{}' from {}", name.ToStringView(), chosen->first.View());
        ConfigEvents::ConfigChangedEvent::Emit(name, ConfigEvents::ConfigChangeCause::Added);
    }

    void ConfigManager::ReportReloadFailure(FileChange& change, PoolString name, String reason) {
        change.ok = false;
        change.error = reason;
        ConfigEvents::ConfigReloadFailedEvent::Emit(name, std::move(reason));
    }

    void ConfigManager::ScannedFiles::Add(Path path, PoolString name) {
        const auto [stem, isNew] = indexOfStem.try_emplace(name, files.size());
        if (isNew) {
            files.push_back({eastl::move(path), name});
            return;
        }
        Path& existing = files[stem->second].first;
        LOG_INFO("[ConfigManager] Config '{}' from {} overrides {}", name.ToStringView(), path.View(), existing.View());
        existing = eastl::move(path);
    }

    bool ConfigManager::ScannedFiles::IsConflicted(PoolString name) const {
        return eastl::find(conflicted.begin(), conflicted.end(), name) != conflicted.end();
    }

    void ConfigManager::ScanDirectory(const Path& dir, ScannedFiles& configs, ScannedFiles& nodeFiles) const {
        Vector<Path> paths;
        Vector<String> stems;
        Vector<ScannedFiles*> kinds;
        const std::expected<void, String> walked = WalkDirectory(dir.View(), WalkMode::Tree, [&](StringView relative, FileKind kind) {
            const StringView extension = PathExtension(relative);
            if (kind == FileKind::File && (extension == kXmlExtension || extension == kBinaryExtension)) {
                const StringView stem = PathStem(relative);
                paths.push_back(dir / relative);
                stems.push_back(String(stem));
                kinds.push_back(IsNodeFilePath(relative) ? &nodeFiles : &configs);

                LOG_DEBUG("[ConfigManager] Found config: {} -> {}", stem, paths.back().View());
            }
            return true;
        });
        if (!walked) {
            // A layer that cannot be listed adds no file: what the walk saw before the failure is dropped with it
            LOG_ERROR("[ConfigManager] Cannot list the config layer {}: {}", dir.View(), walked.error());
            return;
        }

        // One batch for the layer: the names come from the disk, so the form that hashes them
        Vector<StringView> views;
        views.reserve(stems.size());
        for (const String& stem : stems) {
            views.push_back(StringView(stem));
        }
        Vector<PoolString> names(views.size());
        PoolString::InternBatch(Span<const StringView>(views.data(), views.size()), Span<PoolString>(names.data(), names.size()));

        // Whether a stem has a file of each extension, to tell a stem with both from a stem with two files of one kind
        struct StemFiles {
            const Path* xml = nullptr;
            const Path* binary = nullptr;
        };
        UnorderedPoolMap<StemFiles> seenConfigs;
        UnorderedPoolMap<StemFiles> seenNodeFiles;
        const auto seenOf = [&](size_t i) -> StemFiles& { return (kinds[i] == &nodeFiles ? seenNodeFiles : seenConfigs)[names[i]]; };
        for (size_t i = 0; i < paths.size(); ++i) {
            StemFiles& files = seenOf(i);
            (IsBinaryPath(paths[i]) ? files.binary : files.xml) = &paths[i];
        }

        for (size_t i = 0; i < paths.size(); ++i) {
            const StemFiles& files = seenOf(i);
            if (files.xml != nullptr && files.binary != nullptr) {
                if (!kinds[i]->IsConflicted(names[i])) {
                    LOG_ERROR("[ConfigManager] Config '{}' has both {} and {} in one layer, it is not loaded; remove one of them", names[i].ToStringView(), files.xml->View(), files.binary->View());
                    kinds[i]->conflicted.push_back(names[i]);
                }
                continue;
            }
            kinds[i]->Add(eastl::move(paths[i]), names[i]);
        }
    }

    void ConfigManager::LoadContentRoots() {
        LoadContentRoots(ContentRootRegistry::GetInstance());
    }

    void ConfigManager::LoadContentRoots(const ContentRootRegistry& roots) {
        BE_PROFILE_SCOPE("ConfigManager::LoadContentRoots");
        ASSERT(_initialized.load(std::memory_order_acquire));
        for (const ContentRoot& root : roots.All()) {
            const PoolString rootName = PoolString::Intern(root.name);
            {
                LockGuard lock(_writeMutex);
                if (eastl::find(_loadedRoots.begin(), _loadedRoots.end(), rootName) != _loadedRoots.end()) {
                    continue;
                }
                _loadedRoots.push_back(rootName);
            }
            if (const PoolString mount = PoolString::Intern(root.mount); eastl::find(_contentMounts.begin(), _contentMounts.end(), mount) == _contentMounts.end()) {
                _contentMounts.push_back(mount);
                WatchContentMount(mount);
            }
            const ContentRootListing listing = ListContentRootDocuments(GetFileSystem(), root);
            for (const String& error : listing.errors) {
                LOG_ERROR("[ConfigManager] Content root '{}': {}", root.name, error);
            }
            size_t added = 0;
            for (const ContentRootDocument& document : listing.documents) {
                const PoolString name = PoolString::Intern(Format("{}/{}/{}", root.name, root.types[document.typeIndex].folder, document.name));
                added += AddContentDocument(root, document, name) ? 1 : 0;
            }
            LOG_INFO("[ConfigManager] Content root '{}': {} documents", root.name, added);
        }
    }

    bool ConfigManager::AddContentDocument(const ContentRoot& root, const ContentRootDocument& document, PoolString name) {
        ConfigEntry entry;
        entry.filePath = document.realPath;
        entry.contentPath = document.virtualPath;
        if (document.binary) {
            auto content = LoadCheckedBinary(document.realPath, root.types[document.typeIndex].cooker.rootType);
            if (!content) {
                LOG_ERROR("[ConfigManager] Failed to load content document: {} from {}: {}", name.ToStringView(), document.realPath.View(), content.error());
                return false;
            }
            entry.content = eastl::move(*content);
            entry.binary = true;
        } else {
            String failure;
            const bool read = WithConfigText(document.realPath, [&entry, &failure](StringView text) {
                entry.doc = ParseConfigText(text, &failure);
                entry.fileHash = HashFileText(text);
            });
            if (!entry.doc) {
                LOG_ERROR("[ConfigManager] Failed to load content document: {} from {}: {}", name.ToStringView(), document.realPath.View(), read ? failure : DescribeUnreadable(document.realPath));
                return false;
            }
        }
        LockGuard lock(_writeMutex);
        if (_configs.find(name) != _configs.end()) {
            LOG_ERROR("[ConfigManager] Content document '{}' from {}: a config of this name is loaded, the document is not", name.ToStringView(), document.realPath.View());
            return false;
        }
        _configs[name] = eastl::move(entry);
        return true;
    }

    std::expected<void, String> ConfigManager::LoadConfigFile(const Path& path, PoolString name) {
        // The same stem twice in one layer: the first task to get the lock wins
        {
            LockGuard lock(_writeMutex);
            if (_configs.find(name) != _configs.end()) {
                LOG_WARNING("[ConfigManager] Config {} already loaded, skipping duplicate", name.ToStringView());
                return {};
            }
        }

        ConfigEntry entry;
        entry.filePath = path;
        if (IsBinaryPath(path)) {
            auto content = LoadCheckedBinary(path);
            if (!content) {
                return std::unexpected(std::move(content.error()));
            }
            entry.content = eastl::move(*content);
            entry.binary = true;
        } else {
            String failure;
            const bool read = WithConfigText(path, [&entry, &failure](StringView text) {
                entry.doc = ParseConfigText(text, &failure);
                entry.fileHash = HashFileText(text);
            });
            if (!entry.doc) {
                return std::unexpected(read ? failure : DescribeUnreadable(path));
            }
        }

        LockGuard lock(_writeMutex);
        // The file was read outside the lock, so another task may have added the name meanwhile
        if (_configs.find(name) != _configs.end()) {
            LOG_WARNING("[ConfigManager] Config {} was loaded by another thread, discarding duplicate", name.ToStringView());
            return {};
        }
        _configs[name] = eastl::move(entry);
        return {};
    }

    Task<void> ConfigManager::LoadConfigAsync(Path path, PoolString name) {
        LOG_DEBUG("[ConfigManager] Loading config: {}", name.ToStringView());
        if (const auto loaded = LoadConfigFile(path, name); !loaded) {
            LOG_ERROR("[ConfigManager] Failed to load config: {} from {}: {}", name.ToStringView(), path.View(), loaded.error());
        } else {
            LOG_DEBUG("[ConfigManager] Config loaded: {}", name.ToStringView());
        }
        co_return;
    }

}  // namespace BECore
