#include "PanelControl.h"

namespace BECore {

    PanelControlHandle::~PanelControlHandle() {
        Reset();
    }

    PanelControlHandle::PanelControlHandle(PanelControlHandle&& other) noexcept : _token(other._token) {
        other._token = 0;
    }

    PanelControlHandle& PanelControlHandle::operator=(PanelControlHandle&& other) noexcept {
        if (this != &other) {
            Reset();
            _token = other._token;
            other._token = 0;
        }
        return *this;
    }

    void PanelControlHandle::Reset() {
        if (_token != 0) {
            // The registry may be gone already (a test destroys it); there is then nothing to unregister
            if (PanelControlRegistry::IsInstanceCreated()) {
                PanelControlRegistry::GetInstance().Unregister(_token);
            }
            _token = 0;
        }
    }

    PanelControlHandle PanelControlRegistry::Register(IPanelControl& panel) {
        const uint64_t token = _nextToken++;
        _entries.push_back(Entry{&panel, token});
        return PanelControlHandle(token);
    }

    IPanelControl* PanelControlRegistry::Find(StringView id) const {
        for (const Entry& entry : _entries) {
            if (StringView(entry.panel->GetPanelId()) == id) {
                return entry.panel;
            }
        }
        return nullptr;
    }

    Vector<IPanelControl*> PanelControlRegistry::FindOwners(StringView commandId) const {
        Vector<IPanelControl*> owners;
        for (const Entry& entry : _entries) {
            if (StringView(entry.panel->GetOpenCommand()) == commandId) {
                continue;
            }
            for (const String& command : entry.panel->GetPanelCommands()) {
                if (StringView(command) == commandId) {
                    owners.push_back(entry.panel);
                    break;
                }
            }
        }
        return owners;
    }

    void PanelControlRegistry::Unregister(uint64_t token) {
        _entries.erase(eastl::remove_if(_entries.begin(), _entries.end(), [token](const Entry& entry) { return entry.token == token; }), _entries.end());
    }

}  // namespace BECore
