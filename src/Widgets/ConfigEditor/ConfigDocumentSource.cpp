#include "ConfigDocumentSource.h"

#include <BECore/Bindings/BindingData.h>
#include <BECore/Config/ConfigManager.h>
#include <BECore/Config/ConfigNames.h>
#include <BECore/Config/ContentVersion.h>
#include <BECore/Config/XmlDocument.h>
#include <BECore/Control/ControlProperty.h>
#include <BECore/File/Path.h>
#include <BECore/Renderer/Material/MaterialAsset.h>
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
        constexpr StringView kNewBindingsText = "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<Bindings>\n  <context ui=\"BindingUi\"/>\n  <bindings/>\n  <machines/>\n</Bindings>\n";

        constexpr NewFilePlace kNewConfigPlace{.folder = "config/", .suffix = ".xml"};

        /// Why @p text would not open as a document of the word @p word under the stem @p stem; nothing is read from a file
        std::expected<void, String> CheckNewConfig(StringView word, StringView stem, StringView text) {
            XmlDocument document;
            [[maybe_unused]] const bool parsed = document.LoadFromString(String(text));
            ASSERT(parsed);
            const auto opened = ReflectedConfigDocument::Open(stem, document.GetRoot().GetPugiNode());
            if (!opened) {
                return std::unexpected(opened.error());
            }
            if (word == NewContentWords::kBindings && (opened->GetRoot() == nullptr || opened->GetRoot()->type->Name() != BindingsDocument::GetStaticTypeName())) {
                return std::unexpected(String("that name is a config of another type"));
            }
            return {};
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

    void ConfigDocumentSource::AppendNewKinds(Vector<NewContentKind>& out) {
        out.push_back(
            {.create = NewContentWords::kBindings, .path = kNewConfigPlace.Pattern(), .suggested = "config/AppBindings.xml", .document = EditorDocumentKind::Config, .asset = AssetKind::Config});
        out.push_back({.create = NewContentWords::kConfig, .path = kNewConfigPlace.Pattern(), .document = EditorDocumentKind::Config, .asset = AssetKind::Config});
    }

    std::expected<ContentDocument*, ControlError> ConfigDocumentSource::Create(const NewContentRequest& request) {
        const bool bindings = request.create == NewContentWords::kBindings;
        if (!bindings && request.create != NewContentWords::kConfig) {
            return nullptr;
        }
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
        const StringView text = bindings ? kNewBindingsText : kNewConfigText;
        if (const auto openable = CheckNewConfig(request.create, stem, text); !openable) {
            return std::unexpected(MakeControlError(ControlErrors::kInvalidParams, Format("'{}' cannot be made a {}: {}", path, request.create, openable.error())));
        }
        if (!manager.CreateConfig(PoolString::Intern(stem), text)) {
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
