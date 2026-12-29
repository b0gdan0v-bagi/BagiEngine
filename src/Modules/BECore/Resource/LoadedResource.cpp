#include "LoadedResource.h"

#include <Generated/LoadedResource.gen.hpp>

namespace BECore {

    ResourceState LoadedResource::GetState() const {
        return _state;
    }

    PoolString LoadedResource::GetPath() const {
        return _path;
    }

    void LoadedResource::MarkLoaded(PoolString path) {
        _path = path;
        _state = ResourceState::Loaded;
    }

    void LoadedResource::MarkFailed(PoolString path) {
        _path = path;
        _state = ResourceState::Failed;
    }

}  // namespace BECore
