#include "PanelBars.h"

namespace BECore {

    PanelBarHandle PanelBarsRegistry::Register(StringView name, IPanelBar& bar) {
        const uint64_t token = _nextToken++;
        const auto found = _bars.find(name);
        if (found != _bars.end()) {
            LOG_WARNING("[PanelBars] the bar '{}' is registered again, the new one replaces the old one", name);
            found->second = Entry{&bar, token};
        } else {
            _bars.emplace(String(name), Entry{&bar, token});
        }
        return PanelBarHandle(token);
    }

    bool PanelBarsRegistry::Draw(StringView name) {
        if (!IsInstanceCreated()) {
            return false;
        }
        const PanelBarsRegistry& registry = GetInstance();
        const auto found = registry._bars.find(name);
        if (found == registry._bars.end()) {
            return false;
        }
        found->second.bar->DrawBar();
        return true;
    }

    void PanelBarsRegistry::Unregister(uint64_t token) {
        for (auto it = _bars.begin(); it != _bars.end(); ++it) {
            if (it->second.token == token) {
                _bars.erase(it);
                return;
            }
        }
    }

}  // namespace BECore
