#include "ConfigDocumentSource.h"

#include <BECore/Config/ConfigManager.h>
#include <BECore/Config/ContentVersion.h>
#include <BECore/Control/ControlParams.h>
#include <BECore/Control/ControlProperty.h>
#include <Widgets/ConfigEditor/ConfigDocumentAccess.h>
#include <Widgets/ConfigEditor/ConfigDocumentStore.h>
#include <Widgets/EditorLayout/EditorDocumentRows.h>

namespace BECore {

    namespace {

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

        [[nodiscard]] std::expected<void, ControlError> WriteSnapshot(const ContentAddress& address, JsonWriter& writer) override {
            if (auto taken = RequirePathAddress(address); !taken) {
                return taken;
            }
            return WriteConfigSnapshot(Session(), address.path, writer);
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
                return std::unexpected(MakeControlError(ContentDocumentErrors::kSaveFailed, Format("the file of the config '{}' cannot be written", _name.ToStringView())));
            }
            return Vector<String>();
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
            // No node for a `.bin`, which takes no edit
            const XmlNode root = manager.GetConfig(name);
            if (root && !IsContentRoot(root.GetPugiNode().name())) {
                out.push_back(MakeState(manager, name, _store.Find(name)));
            }
        }
    }

    std::expected<ContentDocument*, ControlError> ConfigDocumentSource::Open(StringView path) {
        const ConfigManager& manager = _store.GetConfigManager();
        for (const PoolString name : manager.GetAllConfigNames()) {
            const XmlNode root = manager.GetConfig(name);
            if (!root || StringView(MakeState(manager, name, nullptr).path) != path) {
                continue;
            }
            if (IsContentRoot(root.GetPugiNode().name())) {
                return std::unexpected(
                    MakeControlError(ContentDocumentErrors::kUnsupportedKind, Format("'{}' is a content file (a scene or a node file), which the doc methods do not edit", ShownClientText(path))));
            }
            if (const auto session = _store.HoldTyped(name); !session) {
                return std::unexpected(MakeControlError(ControlErrors::kNotEditable, session.error()));
            }
            return &DocumentOf(name);
        }
        return nullptr;
    }

    ContentDocument* ConfigDocumentSource::Find(StringView id) {
        const StringView kind = EditorDocumentKindName(EditorDocumentKind::Config).ToStringView();
        if (!id.starts_with(kind) || !id.substr(kind.size()).starts_with(':')) {
            return nullptr;
        }
        // Client text: looked up in the pool, never added to it
        const Optional<PoolString> name = PoolString::Find(id.substr(kind.size() + 1));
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
