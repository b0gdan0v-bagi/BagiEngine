#include "ConfigDocumentSource.h"

#include <BECore/Config/ConfigManager.h>
#include <BECore/Config/ConfigNames.h>
#include <BECore/Config/ContentVersion.h>
#include <BECore/Config/XmlDocument.h>
#include <BECore/Control/ControlParams.h>
#include <BECore/Control/ControlProperty.h>
#include <BECore/Cook/ContentRoot.h>
#include <BECore/Cook/EditableConfigs.h>
#include <BECore/File/Path.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/Renderer/Material/MaterialAsset.h>
#include <BECore/Resource/AssetParts.h>
#include <BECore/Widgets/ContentCheck.h>
#include <BECore/Widgets/EditorDocumentRows.h>
#include <BECore/Widgets/XmlShape.h>
#include <Widgets/ConfigEditor/ConfigDocumentAccess.h>
#include <Widgets/ConfigEditor/ConfigDocumentStore.h>
#include <Widgets/ConfigEditor/ReflectedConfigDocument.h>

namespace BECore {

    namespace {

        // An empty file of a type is that type at its defaults
        constexpr StringView kNewConfigText = "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<root/>\n";

        constexpr NewFilePlace kNewConfigPlace{.folder = "config/", .suffix = ".xml"};

        /// The name of no file in particular, under which the row of many files is tried
        constexpr StringView kSampleDocumentName = "new";

        [[nodiscard]] String ConfigPathOf(StringView stem) {
            return Format("{}{}{}", kNewConfigPlace.folder, stem, kNewConfigPlace.suffix);
        }

        /// The folder of the documents of the type @p typeIndex of @p root, ending in a slash
        [[nodiscard]] String TypeFolderOf(const ContentRoot& root, size_t typeIndex) {
            return Format("{}/{}/{}/", root.mount, root.folder, root.types[typeIndex].folder);
        }

        /// A document of a content root with its object at its defaults
        [[nodiscard]] String NewDocumentText(const ContentRoot& root, size_t typeIndex) {
            const StringView part = PartName(root.part);
            return Format("<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<asset>\n  <{}>\n    <{}/>\n  </{}>\n</asset>\n", part, root.types[typeIndex].cooker.rootType, part);
        }

        /// Why a new file holding @p text would not open under the config name @p name as objects that pass the check of their type; nothing is read from a file
        std::expected<void, String> CheckNewConfig(const ConfigTypeRegistries& types, StringView name, StringView text) {
            XmlDocument document;
            if (!document.LoadFromString(String(text))) {
                return std::unexpected(String("the text of a new file does not parse"));
            }
            const auto opened = ReflectedConfigDocument::Open(name, document.GetRoot().GetPugiNode(), types.cookers, types.roots, types.editable);
            if (!opened) {
                return std::unexpected(opened.error());
            }
            const ReflectedConfigDocument::Object* const root = opened->GetRoot();
            const ConfigCheckFunction* const check = root != nullptr ? types.editable.FindCheck(root->type->Name()) : nullptr;
            if (check != nullptr) {
                if (const Vector<String> reasons = (*check)(root->object.Get()); !reasons.empty()) {
                    return std::unexpected(Format("a new file fails the check of its type: {}", reasons.front()));
                }
            }
            return {};
        }

        /// Whether the files named @p stem are another source's: the sprite library's, or a shape's
        bool IsOtherSourceStem(StringView stem) {
            return stem == PoolString(ConfigNames::textureLibrary).ToStringView() || XmlShapeRegistry::GetInstance().FindByStem(stem) != nullptr;
        }

        /// What a new file named @p stem holds when a registration by stem claims it
        StringView NewTextOfStem(const ConfigTypeRegistries& types, StringView stem) {
            const EditableConfigEntry* const entry = types.editable.FindByStem(stem);
            // A cooker wins over an editable config, as in `ReflectedConfigDocument::Open`
            return types.cookers.Find(stem) == nullptr && entry != nullptr && !entry->newText.empty() ? entry->newText : kNewConfigText;
        }

        /// The registration of documents found by their root element that @p word makes, or null
        const EditableConfigEntry* FindByCreateWord(const EditableConfigRegistry& editable, StringView word) {
            if (word.empty() || word == NewContentWords::kConfig) {
                return nullptr;
            }
            for (const EditableConfigEntry& entry : editable.All()) {
                if (!entry.rootElement.empty() && entry.createWord == word && !entry.newText.empty()) {
                    return &entry;
                }
            }
            return nullptr;
        }

        std::unexpected<ControlError> RefuseUnmade(StringView path, StringView word, StringView reason) {
            return std::unexpected(MakeControlError(ControlErrors::kInvalidParams, Format("'{}' cannot be made a {}: {}", path, word, reason)));
        }

        /// Whether the config @p name, of the document element @p root, is a file of this source: the sprite library, the content files and the files
        /// that have a shape (`XmlShapeDocumentSource`: one id is one row) are others'
        bool IsSourceFile(PoolString name, const XmlNode& root) {
            // No node for a `.bin`, which takes no edit
            return root && name != ConfigNames::textureLibrary && !IsContentRoot(root.GetPugiNode().name()) && XmlShapeRegistry::GetInstance().FindByStem(name.ToStringView()) == nullptr;
        }

        EditorDocumentState MakeState(const ConfigManager& manager, PoolString name, const ConfigDocumentSession* session) {
            return MakeConfigDocument(manager, EditorDocumentKind::Config, name.ToStringView(), session != nullptr && session->HasUnsavedEdits(), name);
        }

    }  // namespace

    /// A held session of the store as a document; it keeps the name only, and asks the store in each call
    class ConfigContentDocument final : public ContentDocument {
    public:
        ConfigContentDocument(ConfigDocumentStore& store, PoolString name, MoveOnlyFunction<void()>& written) : _store(store), _written(written), _name(name) {}

        [[nodiscard]] EditorDocumentState GetInfo() const override {
            return MakeState(_store.GetConfigManager(), _name, _store.Find(_name));
        }

        [[nodiscard]] std::expected<PropertyValue, ControlError> Get(const ContentAddress& address) override {
            if (const auto taken = RequirePathAddress(address); !taken) {
                return std::unexpected(taken.error());
            }
            return ReadConfigValue(Session(), address.path);
        }

        [[nodiscard]] std::expected<void, ControlError> WriteValue(const ContentAddress& address, JsonWriter& writer) override {
            if (auto taken = RequirePathAddress(address); !taken) {
                return taken;
            }
            if (NamesConfigDeclaration(Session(), address.path)) {
                return WriteConfigSnapshot(Session(), address.path, writer);
            }
            return ContentDocument::WriteValue(address, writer);
        }

        [[nodiscard]] std::expected<void, ControlError> Set(const ContentAddress& address, const PropertyValue& value) override {
            if (auto taken = RequirePathAddress(address); !taken) {
                return taken;
            }
            std::expected<void, ControlError> written = WriteConfigValue(Session(), address.path, value);
            if (written) {
                _written();
            }
            return written;
        }

        [[nodiscard]] std::expected<bool, ControlError> Put(const ContentAddress& address, JsonView value) override {
            if (auto taken = RequirePathAddress(address); !taken) {
                return std::unexpected(taken.error());
            }
            std::expected<bool, ControlError> changed = PutConfigValue(Session(), address.path, value);
            if (changed && *changed) {
                _written();
            }
            return changed;
        }

        [[nodiscard]] std::expected<ListEditResult, ControlError> ListInsert(const ContentAddress& address, Optional<size_t> at, StringView type, Optional<JsonView> element) override {
            if (auto taken = RequirePathAddress(address); !taken) {
                return std::unexpected(taken.error());
            }
            std::expected<ListEditResult, ControlError> inserted = InsertConfigListElement(Session(), address.path, at, type, element);
            if (inserted) {
                _written();
            }
            return inserted;
        }

        [[nodiscard]] std::expected<ListEditResult, ControlError> ListRemove(const ContentAddress& address, size_t at) override {
            if (auto taken = RequirePathAddress(address); !taken) {
                return std::unexpected(taken.error());
            }
            std::expected<ListEditResult, ControlError> removed = RemoveConfigListElement(Session(), address.path, at);
            if (removed) {
                _written();
            }
            return removed;
        }

        [[nodiscard]] std::expected<void, ControlError> WriteSnapshot(const ContentAddress& address, JsonWriter& writer) override {
            if (auto taken = RequirePathAddress(address); !taken) {
                return taken;
            }
            return WriteConfigSnapshot(Session(), address.path, writer);
        }

        [[nodiscard]] std::expected<void, ControlError> Validate(const ContentCheckSources& sources, ContentFindings& findings) override {
            return ValidateConfigSession(Session(), sources.references, findings);
        }

        [[nodiscard]] std::expected<Vector<String>, ControlError> Save() override {
            ConfigDocumentSession& session = Session();
            // A save of a session writes the file even with nothing to write
            if (!session.HasUnsavedEdits()) {
                return Vector<String>();
            }
            const bool saved = session.Save();
            _written();
            if (!saved) {
                // The reasons are the check's, and the edits stay: a client undoes or fixes the value and saves again
                if (!session.GetSaveRefusal().empty()) {
                    return std::unexpected(MakeControlError(ContentDocumentErrors::kSaveFailed, Format("the config '{}' is not written: {}", _name.ToStringView(), session.DescribeSaveRefusal())));
                }
                return std::unexpected(MakeControlError(ContentDocumentErrors::kSaveFailed, Format("the file of the config '{}' cannot be written", _name.ToStringView())));
            }
            return Vector<String>();
        }

        /// The history of the session: the one the Config Editor's Ctrl+Z and History panel use
        [[nodiscard]] std::expected<CommandHistory*, ControlError> GetHistory() override {
            return &Session().GetHistory();
        }

        [[nodiscard]] std::expected<EditResult, ControlError> JumpTo(size_t position) override {
            // The session's view follows the version of the history; `written` makes the panel's own view again as after its undo
            const EditResult result = Session().JumpTo(position, [](StringView) {});
            if (result != EditResult::NothingToDo) {
                _written();
            }
            return result;
        }

    private:
        /// A document is handed out for a held session only, which the store keeps while it keeps its manager
        [[nodiscard]] ConfigDocumentSession& Session() const {
            ConfigDocumentSession* const session = _store.FindHeld(_name);
            ASSERT(session != nullptr);
            return *session;
        }

        ConfigDocumentStore& _store;
        MoveOnlyFunction<void()>& _written;
        PoolString _name;
    };

    ConfigDocumentSource::ConfigDocumentSource(ConfigDocumentStore& store, MoveOnlyFunction<void()> written) : _store(store), _written(std::move(written)) {}

    ConfigDocumentSource::~ConfigDocumentSource() = default;

    void ConfigDocumentSource::AppendFiles(Vector<EditorDocumentState>& out) {
        const ConfigManager& manager = _store.GetConfigManager();
        for (const PoolString name : manager.GetAllConfigNames()) {
            if (IsSourceFile(name, manager.GetConfig(name))) {
                EditorDocumentState state = MakeState(manager, name, _store.Find(name));
                // A material under config/ is loaded as a config too; its row is the material source's
                if (!StringView(state.path).ends_with(kMaterialFileSuffix)) {
                    out.push_back(std::move(state));
                }
            }
        }
    }

    std::expected<ContentDocument*, ControlError> ConfigDocumentSource::Open(StringView path) {
        if (path.ends_with(kMaterialFileSuffix)) {
            return nullptr;
        }
        const ConfigManager& manager = _store.GetConfigManager();
        for (const PoolString name : manager.GetAllConfigNames()) {
            // Another source's file is left to it, whichever of the two is asked first
            if (!IsSourceFile(name, manager.GetConfig(name)) || StringView(MakeState(manager, name, nullptr).path) != path) {
                continue;
            }
            if (const auto session = _store.HoldTyped(name); !session) {
                return std::unexpected(MakeControlError(ControlErrors::kNotEditable, session.error()));
            }
            return &DocumentOf(name);
        }
        return nullptr;
    }

    void ConfigDocumentSource::AppendStemKind(StringView stem, StringView text, Vector<NewContentKind>& out) const {
        const ConfigManager& manager = _store.GetConfigManager();
        NewContentKind kind{.path = ConfigPathOf(stem), .document = EditorDocumentKind::Config, .asset = AssetKind::Config};
        kind.taken = manager.HasConfig(stem) || manager.GetFileSystem().Exists(kind.path);
        // A type is tried only for a file that is not there
        const std::expected<void, String> openable = kind.taken ? std::expected<void, String>() : CheckNewConfig(_store.GetTypes(), stem, text);
        if (openable) {
            kind.create = NewContentWords::kConfig;
            kind.suggested = kind.path;
        } else {
            kind.reason = openable.error();
        }
        out.push_back(std::move(kind));
    }

    void ConfigDocumentSource::AppendNewKinds(Vector<NewContentKind>& out) {
        const ConfigTypeRegistries& types = _store.GetTypes();
        for (const EditableConfigEntry& entry : types.editable.All()) {
            if (!entry.stem.empty()) {
                if (types.cookers.Find(entry.stem) == nullptr && !IsOtherSourceStem(entry.stem)) {
                    AppendStemKind(entry.stem, NewTextOfStem(types, entry.stem), out);
                }
                continue;
            }
            // A registration with no word or no text gives a row with neither `create` nor `reason`, which `ContentKindsTest` refuses
            NewContentKind kind{.path = kNewConfigPlace.Pattern(), .document = EditorDocumentKind::Config, .asset = AssetKind::Config};
            if (!entry.createWord.empty() && !entry.newText.empty()) {
                if (const auto openable = CheckNewConfig(types, kSampleDocumentName, entry.newText)) {
                    kind.create = entry.createWord;
                    if (!entry.newStem.empty()) {
                        kind.suggested = ConfigPathOf(entry.newStem);
                    }
                } else {
                    kind.reason = openable.error();
                }
            }
            out.push_back(std::move(kind));
        }
        for (const ContentCooker& cooker : types.cookers.All()) {
            if (!IsOtherSourceStem(cooker.stem)) {
                AppendStemKind(cooker.stem, NewTextOfStem(types, cooker.stem), out);
            }
        }
        for (const ContentRoot& root : types.roots.All()) {
            for (size_t i = 0; i < root.types.size(); ++i) {
                const String folder = TypeFolderOf(root, i);
                const NewFilePlace place{.folder = folder, .suffix = root.suffix, .subfolders = true};
                NewContentKind kind{.path = place.Pattern(), .document = EditorDocumentKind::Config, .asset = AssetKind::Config};
                const String name = Format("{}/{}/{}", root.name, root.types[i].folder, kSampleDocumentName);
                if (const auto openable = CheckNewConfig(types, name, NewDocumentText(root, i))) {
                    kind.create = NewContentWords::kConfig;
                    kind.suggested = Format("{}{}{}", folder, kSampleDocumentName, root.suffix);
                } else {
                    kind.reason = openable.error();
                }
                out.push_back(std::move(kind));
            }
        }
    }

    std::expected<ContentDocument*, ControlError> ConfigDocumentSource::Create(const NewContentRequest& request) {
        const ConfigTypeRegistries& types = _store.GetTypes();
        const EditableConfigEntry* const byRoot = FindByCreateWord(types.editable, request.create);
        if (byRoot == nullptr && request.create != NewContentWords::kConfig) {
            return nullptr;
        }
        if (byRoot == nullptr) {
            StringView inRoot;
            for (const ContentRoot& root : types.roots.All()) {
                for (size_t i = 0; i < root.types.size(); ++i) {
                    if (request.path.starts_with(StringView(TypeFolderOf(root, i)))) {
                        return CreateContentFile(root, i, request.path);
                    }
                }
                if (request.path.starts_with(StringView(Format("{}/{}/", root.mount, root.folder)))) {
                    inRoot = root.name;
                }
            }
            if (!inRoot.empty()) {
                return RefuseUnmade(ShownClientText(request.path), request.create,
                                    Format("it is in no type folder of the content root '{}': the paths of doc_list {{creatable: true}} name them", inRoot));
            }
        }
        return CreateConfigFile(request, byRoot);
    }

    std::expected<ContentDocument*, ControlError> ConfigDocumentSource::CreateConfigFile(const NewContentRequest& request, const EditableConfigEntry* byRoot) {
        const StringView path = request.path;
        if (const auto fits = CheckNewDocumentPath(request.create, kNewConfigPlace, path); !fits) {
            return std::unexpected(fits.error());
        }
        ConfigManager& manager = _store.GetConfigManager();
        const StringView stem = PathStem(path);
        // A config is found by its file name, whichever folder and layer holds it
        if (manager.HasConfig(stem) || manager.GetFileSystem().Exists(path)) {
            return RefuseTakenPath(path);
        }
        const ConfigTypeRegistries& types = _store.GetTypes();
        StringView text;
        if (byRoot == nullptr) {
            text = NewTextOfStem(types, stem);
        } else {
            const ContentCooker* const cooker = types.cookers.Find(stem);
            const EditableConfigEntry* const byStem = types.editable.FindByStem(stem);
            // A registration by stem wins over one by root element, so the new file would open as its type
            const StringView claimed = cooker != nullptr ? cooker->rootType : byStem != nullptr ? byStem->rootType : StringView();
            if ((!claimed.empty() && claimed != byRoot->rootType) || IsOtherSourceStem(stem)) {
                return RefuseUnmade(path, request.create, "that name is a config of another type");
            }
            text = byRoot->newText;
        }
        if (const auto openable = CheckNewConfig(types, stem, text); !openable) {
            return RefuseUnmade(path, request.create, openable.error());
        }
        if (!manager.CreateConfig(PoolString::Intern(stem), text)) {
            return std::unexpected(MakeControlError(ContentDocumentErrors::kSaveFailed, Format("'{}' cannot be written: the log says why", path)));
        }
        return Open(path);
    }

    std::expected<ContentDocument*, ControlError> ConfigDocumentSource::CreateContentFile(const ContentRoot& root, size_t typeIndex, StringView path) {
        const String folder = TypeFolderOf(root, typeIndex);
        const NewFilePlace place{.folder = folder, .suffix = root.suffix, .subfolders = true};
        if (const auto fits = CheckNewDocumentPath(NewContentWords::kConfig, place, path); !fits) {
            return std::unexpected(fits.error());
        }
        ConfigManager& manager = _store.GetConfigManager();
        const StringView id = path.substr(folder.size(), path.size() - folder.size() - root.suffix.size());
        const String name = Format("{}/{}/{}", root.name, root.types[typeIndex].folder, id);
        const String cooked = Format("{}{}", path.substr(0, path.size() - root.suffix.size()), BinarySuffixOf(root.suffix));
        // Either form in a layer holds the document
        if (manager.HasConfig(StringView(name)) || manager.GetFileSystem().Exists(path) || manager.GetFileSystem().Exists(cooked)) {
            return RefuseTakenPath(path);
        }
        const String text = NewDocumentText(root, typeIndex);
        if (const auto openable = CheckNewConfig(_store.GetTypes(), name, text); !openable) {
            return RefuseUnmade(path, NewContentWords::kConfig, openable.error());
        }
        if (!manager.CreateContentDocument(root, typeIndex, id, text)) {
            return std::unexpected(MakeControlError(ContentDocumentErrors::kSaveFailed, Format("'{}' cannot be written: the log says why", path)));
        }
        return Open(path);
    }

    ContentDocument* ConfigDocumentSource::Find(StringView id) {
        const Optional<StringView> text = DocumentIdName(EditorDocumentKind::Config, id);
        if (!text) {
            return nullptr;
        }
        // Client text: looked up in the pool, never added to it
        const Optional<PoolString> name = PoolString::Find(*text);
        if (!name || _store.FindHeld(*name) == nullptr) {
            return nullptr;
        }
        return &DocumentOf(*name);
    }

    ContentDocument& ConfigDocumentSource::DocumentOf(PoolString name) {
        UniquePtr<ConfigContentDocument>& document = _documents[name];
        if (!document) {
            document = MakeUnique<ConfigContentDocument>(_store, name, _written);
        }
        return *document;
    }

}  // namespace BECore
