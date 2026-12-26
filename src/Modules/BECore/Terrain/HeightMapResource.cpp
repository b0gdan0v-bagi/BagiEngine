#include "HeightMapResource.h"

#include <Generated/HeightMapResource.gen.hpp>

namespace BECore {

    IntrusivePtr<HeightMapResource> HeightMapResource::Create(PoolString path, Vector<uint8_t> bytes) {
        IntrusivePtr<HeightMapResource> resource = New<HeightMapResource>();
        resource->_path = path;
        resource->_state = ResourceState::Loaded;
        resource->_bytes = std::move(bytes);
        return resource;
    }

    IntrusivePtr<HeightMapResource> HeightMapResource::CreateFailed(PoolString path) {
        IntrusivePtr<HeightMapResource> resource = New<HeightMapResource>();
        resource->_path = path;
        resource->_state = ResourceState::Failed;
        return resource;
    }

    ResourceState HeightMapResource::GetState() const {
        return _state;
    }

    PoolString HeightMapResource::GetPath() const {
        return _path;
    }

    uint64_t HeightMapResource::GetMemoryUsage() const {
        return sizeof(HeightMapResource) + _bytes.capacity();
    }

    PoolString HeightMapResource::GetTypeName() const {
        return "HeightMapResource"_intern;
    }

}  // namespace BECore
