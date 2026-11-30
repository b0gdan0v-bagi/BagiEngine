#include "ConfigDocumentStore.h"

#include <BECore/Config/ConfigManager.h>
#include <BECore/GameManager/CoreManager.h>

namespace BECore {

    void ConfigDocumentStore::Initialize() {
        Subscribe<ConfigEvents::ConfigChangedEvent, &ConfigDocumentStore::OnConfigChanged>(this);
    }

    void ConfigDocumentStore::UseConfigManager(ConfigManager* manager) {
        // A session works on the manager it was opened over
        _sessions.clear();
        _selected = PoolString{};
        _configManager = manager;
    }

    ConfigManager& ConfigDocumentStore::GetConfigManager() const {
        return _configManager != nullptr ? *_configManager : CoreManager::GetConfigManager();
    }

    ConfigDocumentStore::Entry& ConfigDocumentStore::FindOrOpen(PoolString name) {
        Entry& entry = _sessions[name];
        if (!entry.session) {
            entry.session = MakeUnique<ConfigDocumentSession>(GetConfigManager(), name);
        }
        return entry;
    }

    void ConfigDocumentStore::Select(PoolString name) {
        // The notice belongs to one look at a config
        if (ConfigDocumentSession* const shown = GetSelected()) {
            shown->SetChangedOnDiskNotice(false);
        }
        const PoolString left = eastl::exchange(_selected, name);
        if (left != name) {
            const auto it = _sessions.find(left);
            if (it != _sessions.end() && !it->second.held && !it->second.session->HasUnsavedEdits()) {
                _sessions.erase(it);
            }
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

    ConfigDocumentSession* ConfigDocumentStore::Find(PoolString name) const {
        const auto it = _sessions.find(name);
        return it != _sessions.end() ? it->second.session.get() : nullptr;
    }

    ConfigDocumentSession* ConfigDocumentStore::FindHeld(PoolString name) const {
        const auto it = _sessions.find(name);
        return it != _sessions.end() && it->second.held ? it->second.session.get() : nullptr;
    }

    void ConfigDocumentStore::ForEachHeld(FunctionRef<void(ConfigDocumentSession&)> visit) const {
        for (const auto& [name, entry] : _sessions) {
            if (entry.held) {
                visit(*entry.session);
            }
        }
    }

    bool ConfigDocumentStore::DropForChange(PoolString name) {
        const auto it = _sessions.find(name);
        if (it == _sessions.end()) {
            return false;
        }
        const bool selected = name == _selected;
        const bool lostEdits = it->second.session->HasUnsavedEdits();
        if (lostEdits && !selected) {
            LOG_WARNING("[ConfigDocumentStore] '{}' changed under the editor: its unsaved edits are dropped", name.ToStringView());
        }
        if (!selected && !it->second.held) {
            _sessions.erase(it);
            return lostEdits;
        }
        it->second.session->Reset();
        if (lostEdits && selected) {
            it->second.session->SetChangedOnDiskNotice(true);
        }
        return lostEdits;
    }

    void ConfigDocumentStore::OnConfigChanged(const ConfigEvents::ConfigChangedEvent& event) {
        const ConfigDocumentSession* const session = Find(event.name);
        if (session != nullptr && !session->IsMakingOwnChange()) {
            DropForChange(event.name);
        }
    }

}  // namespace BECore
