#include "PanelDataSources.h"

namespace BECore {

    PanelSourceHandle PanelDataSources::Register(StringView name, PanelSourceProvider provider) {
        return PanelSourceHandle(_sources.Register(name, std::move(provider)));
    }

    TypedRef PanelDataSources::Find(StringView name) const {
        PanelSourceProvider* const provider = _sources.Find(name);
        return provider != nullptr && *provider ? (*provider)() : TypedRef{};
    }

    bool PanelDataSources::Contains(StringView name) const {
        return _sources.Contains(name);
    }

    void PanelDataSources::SetParent(const PanelDataSources* parent) {
        _sources.SetParent(parent != nullptr ? &parent->_sources : nullptr);
    }

}  // namespace BECore
