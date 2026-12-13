#include "PhysicsLayers.h"

namespace BECore {

    PoolString PhysicsLayers::Resolve(PoolString name) {
        return name.Empty() ? "Default"_intern : name;
    }

    uint64_t PhysicsLayers::GetBit(PoolString name) {
        name = Resolve(name);
        auto found = eastl::find(_names.begin(), _names.end(), name);
        if (found == _names.end()) {
            if (_names.size() == kMaxLayers) {
                if (!_fullReported) {
                    _fullReported = true;
                    LOG_ERROR("Physics: a world has {} collision layers at most, so the layer '{}' and those after it meet nothing", kMaxLayers, name.CStr());
                }
                return 0;
            }
            _names.push_back(name);
            found = _names.end() - 1;
        }
        return uint64_t{1} << (found - _names.begin());
    }

    uint64_t PhysicsLayers::GetMask(Span<const PoolString> names) {
        if (names.empty()) {
            return ~uint64_t{0};
        }
        uint64_t mask = 0;
        for (const PoolString name : names) {
            mask |= GetBit(name);
        }
        return mask;
    }

    uint64_t PhysicsLayers::FindMask(Span<const PoolString> names) const {
        uint64_t mask = 0;
        for (const PoolString name : names) {
            const auto found = eastl::find(_names.begin(), _names.end(), Resolve(name));
            if (found != _names.end()) {
                mask |= uint64_t{1} << (found - _names.begin());
            }
        }
        return mask;
    }

    void PhysicsLayers::Clear() {
        _names.clear();
        _fullReported = false;
    }

}  // namespace BECore
