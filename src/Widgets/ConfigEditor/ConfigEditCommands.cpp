#include "ConfigEditCommands.h"

#include <EASTL/algorithm.h>

namespace BECore {

    bool ConfigFieldsCommand::Absorb(IEditCommand& newer) {
        auto* const other = dynamic_cast<ConfigFieldsCommand*>(&newer);
        if (other == nullptr || other->_address != _address || other->_type != _type) {
            return false;
        }
        for (ReflectedFieldChange& change : other->_changes) {
            const auto older = eastl::find_if(_changes.begin(), _changes.end(), [&change](const ReflectedFieldChange& held) { return held.field == change.field; });
            if (older != _changes.end()) {
                older->after = eastl::move(change.after);
            } else {
                _changes.push_back(eastl::move(change));
            }
        }
        _changes.erase(eastl::remove_if(_changes.begin(), _changes.end(), [](const ReflectedFieldChange& change) { return change.before == change.after; }), _changes.end());
        return true;
    }

}  // namespace BECore
