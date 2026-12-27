#include "ConfigDocumentStore.h"

#include <BECore/Config/ConfigManager.h>
#include <BECore/GameManager/CoreManager.h>
#include <EASTL/algorithm.h>
#include <Widgets/EditorLayout/EditorUndo.h>

namespace BECore {

    namespace {

        /// One count over every store, so that the epochs of two are never the same
        uint32_t NextEpoch() {
            static uint32_t epoch = 0;
            return ++epoch;
        }

    }  // namespace

    ConfigDocumentStore::ConfigDocumentStore(ConfigTypeRegistries types) : _types(types), _epoch(NextEpoch()) {}

    ConfigDocumentStore::~ConfigDocumentStore() {
        for (const auto& [name, entry] : _sessions) {
            if (entry.session->HasUnsavedEdits()) {
                LOG_WARNING("[ConfigDocumentStore] '{}': the editor is closed, its unsaved edits are dropped", name.ToStringView());
            }
        }
    }

    void ConfigDocumentStore::Initialize() {
        Subscribe<ConfigEvents::ConfigChangedEvent, &ConfigDocumentStore::OnConfigChanged>(this);
        Subscribe<ConfigEvents::ConfigReloadFailedEvent, &ConfigDocumentStore::OnReloadFailed>(this);
    }

    void ConfigDocumentStore::UseConfigManager(ConfigManager* manager) {
        // A session works on the manager it was opened over
        _sessions.clear();
        _selected = PoolString{};
        _configManager = manager;
        _epoch = NextEpoch();
    }

    ConfigManager& ConfigDocumentStore::GetConfigManager() const {
        return _configManager != nullptr ? *_configManager : CoreManager::GetConfigManager();
    }

    ConfigDocumentStore::Entry& ConfigDocumentStore::FindOrOpen(PoolString name) {
        Entry& entry = _sessions[name];
        if (!entry.session) {
            entry.session = MakeUnique<ConfigDocumentSession>(GetConfigManager(), name, _types.cookers, _types.roots, _types.editable);
        }
        return entry;
    }

    void ConfigDocumentStore::DropUnwanted(PoolString name) {
        const auto it = _sessions.find(name);
        if (it != _sessions.end() && name != _selected && !it->second.held && !it->second.IsShown() && !it->second.session->HasUnsavedEdits()) {
            _sessions.erase(it);
        }
    }

    void ConfigDocumentStore::Select(PoolString name) {
        // The notice belongs to one look at a config, and a window that shows it is still looking
        if (const auto it = _sessions.find(_selected); it != _sessions.end() && !it->second.IsShown()) {
            it->second.session->SetChangedOnDiskNotice(false);
        }
        const PoolString left = eastl::exchange(_selected, name);
        if (left != name) {
            DropUnwanted(left);
        }
        if (!name.Empty()) {
            FindOrOpen(name);
        }
    }

    ConfigDocumentSession& ConfigDocumentStore::Hold(PoolString name) {
        Entry& entry = FindOrOpen(name);
        entry.held = true;
        return *entry.session;
    }

    std::expected<ConfigDocumentSession*, String> ConfigDocumentStore::HoldTyped(PoolString name) {
        const bool known = Find(name) != nullptr;
        ConfigDocumentSession& session = *FindOrOpen(name).session;
        if (session.GetDocument() != nullptr) {
            return &Hold(name);
        }
        String note = session.GetTextModeNote();
        if (!known) {
            _sessions.erase(name);
        }
        return std::unexpected(std::move(note));
    }

    ConfigDocumentSession& ConfigDocumentStore::Show(PoolString name, const void* viewer) {
        Entry& entry = FindOrOpen(name);
        if (eastl::find(entry.viewers.begin(), entry.viewers.end(), viewer) == entry.viewers.end()) {
            entry.viewers.push_back(viewer);
        }
        return *entry.session;
    }

    void ConfigDocumentStore::Unshow(PoolString name, const void* viewer) {
        const auto it = _sessions.find(name);
        if (it == _sessions.end()) {
            return;
        }
        Vector<const void*>& viewers = it->second.viewers;
        if (auto* const found = eastl::find(viewers.begin(), viewers.end(), viewer); found != viewers.end()) {
            viewers.erase(found);
            DropUnwanted(name);
        }
    }

    bool ConfigDocumentStore::IsShown(PoolString name) const {
        const auto it = _sessions.find(name);
        return it != _sessions.end() && it->second.IsShown();
    }

    ConfigDocumentSession* ConfigDocumentStore::Find(PoolString name) const {
        const auto it = _sessions.find(name);
        return it != _sessions.end() ? it->second.session.get() : nullptr;
    }

    ConfigDocumentSession* ConfigDocumentStore::FindHeld(PoolString name) const {
        const auto it = _sessions.find(name);
        return it != _sessions.end() && it->second.held ? it->second.session.get() : nullptr;
    }

    void ConfigDocumentStore::ForEachSession(FunctionRef<void(ConfigDocumentSession&)> visit) const {
        for (const auto& [name, entry] : _sessions) {
            visit(*entry.session);
        }
    }

    bool ConfigDocumentStore::DropForChange(PoolString name) {
        const auto it = _sessions.find(name);
        if (it == _sessions.end()) {
            return false;
        }
        const bool selected = name == _selected;
        const bool seen = selected || it->second.IsShown();
        const bool lostEdits = it->second.session->HasUnsavedEdits();
        if (lostEdits && !selected) {
            LOG_WARNING("[ConfigDocumentStore] '{}' changed under the editor: its unsaved edits are dropped", name.ToStringView());
        }
        if (!seen && !it->second.held) {
            _sessions.erase(it);
            return lostEdits;
        }
        it->second.session->Reset();
        if (lostEdits) {
            it->second.session->NoteLostEdits();
        }
        if (lostEdits && seen) {
            it->second.session->SetChangedOnDiskNotice(true);
        }
        return lostEdits;
    }

    void ConfigDocumentStore::ReleaseSave(const IUndoTarget& claimant) {
        if (_saveClaimant == &claimant) {
            _saveClaimant = nullptr;
        }
    }

    bool ConfigDocumentStore::IsSaveClaimed() const {
        return _saveClaimant != nullptr && EditorUndoRegistry::GetInstance().IsTarget(*_saveClaimant);
    }

    void ConfigDocumentStore::OnConfigChanged(const ConfigEvents::ConfigChangedEvent& event) {
        const ConfigDocumentSession* const session = Find(event.name);
        if (session != nullptr && !session->IsMakingOwnChange()) {
            DropForChange(event.name);
        }
    }

    void ConfigDocumentStore::OnReloadFailed(const ConfigEvents::ConfigReloadFailedEvent& event) {
        if (ConfigDocumentSession* const session = Find(event.name)) {
            session->SetReloadFailedNotice(true);
        }
    }

    ConfigDocumentStoreHandle& ConfigDocumentStoreHandle::operator=(ConfigDocumentStoreHandle&& other) noexcept {
        if (this != &other) {
            Reset();
            _token = eastl::exchange(other._token, 0);
        }
        return *this;
    }

    void ConfigDocumentStoreHandle::Reset() {
        // The registry may be gone already (a test destroys it); there is then nothing to unregister
        if (_token != 0 && ConfigDocumentStoreRegistry::IsInstanceCreated()) {
            ConfigDocumentStoreRegistry::GetInstance().Unregister(_token);
        }
        _token = 0;
    }

    ConfigDocumentStoreHandle ConfigDocumentStoreRegistry::Register(ConfigDocumentStore& store) {
        if (_store != nullptr && _store != &store) {
            LOG_WARNING("[ConfigDocumentStore] a store is registered again, the new one replaces the old one");
        }
        _store = &store;
        _token = ++_lastToken;
        return ConfigDocumentStoreHandle(_token);
    }

    void ConfigDocumentStoreRegistry::Unregister(uint32_t token) {
        if (token == _token) {
            _store = nullptr;
            _token = 0;
        }
    }

}  // namespace BECore
