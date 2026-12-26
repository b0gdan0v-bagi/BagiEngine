#include "PanelCatalog.h"

#include <Widgets/EditorLayout/EditorHost.h>

namespace BECore {

    PanelCatalogHandle::~PanelCatalogHandle() {
        Reset();
    }

    PanelCatalogHandle::PanelCatalogHandle(PanelCatalogHandle&& other) noexcept : _token(other._token) {
        other._token = 0;
    }

    PanelCatalogHandle& PanelCatalogHandle::operator=(PanelCatalogHandle&& other) noexcept {
        if (this != &other) {
            Reset();
            _token = other._token;
            other._token = 0;
        }
        return *this;
    }

    void PanelCatalogHandle::Reset() {
        if (_token != 0) {
            // The catalogue may be gone already (a test destroys it); there is then nothing to remove
            if (PanelCatalog::IsInstanceCreated()) {
                PanelCatalog::GetInstance().Unregister(_token);
            }
            _token = 0;
        }
    }

    PanelCatalogHandle PanelCatalog::Register(PanelCatalogEntry entry) {
        const uint64_t token = _nextToken++;
        _entries.push_back(std::move(entry));
        _tokens.push_back(token);
        ++_version;
        return PanelCatalogHandle(token);
    }

    const PanelCatalogEntry* PanelCatalog::Find(PoolString id) const {
        for (const PanelCatalogEntry& entry : _entries) {
            if (entry.id == id) {
                return &entry;
            }
        }
        return nullptr;
    }

    void PanelCatalog::Unregister(uint64_t token) {
        const auto found = eastl::find(_tokens.begin(), _tokens.end(), token);
        if (found != _tokens.end()) {
            _entries.erase(_entries.begin() + (found - _tokens.begin()));
            _tokens.erase(found);
            ++_version;
        }
    }

    Optional<PanelCatalogEntry> MakePanelCatalogEntry(const PanelAsset& asset, IEditorPanel& panel, bool hosted) {
        const bool window = asset.window == PanelWindowKind::Docked || asset.window == PanelWindowKind::Floating;
        if (!window || (asset.command.empty() && !hosted) || !IsEditorCommandAvailable(asset.command)) {
            return std::nullopt;
        }
        PanelCatalogEntry entry;
        entry.id = PoolString::Intern(StringView(asset.id));
        entry.window = Format("{}###{}", asset.title, asset.id);
        entry.label = asset.tab.empty() ? asset.title : asset.tab;
        entry.icon = asset.icon;
        entry.command = asset.command;
        entry.place = asset.place;
        if (entry.place == PanelPlace::Default) {
            entry.place = asset.window == PanelWindowKind::Floating ? PanelPlace::Window : PanelPlace::Bottom;
        }
        entry.pin = asset.pin;
        entry.panel = &panel;
        entry.description = asset.description;
        entry.category = asset.category;
        entry.width = asset.width;
        entry.height = asset.height;
        return entry;
    }

}  // namespace BECore
