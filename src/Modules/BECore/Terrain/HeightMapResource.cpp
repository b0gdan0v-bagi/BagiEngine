#include "HeightMapResource.h"

#include <Generated/HeightMapResource.gen.hpp>

namespace BECore {

    IntrusivePtr<HeightMapResource> HeightMapResource::Create(PoolString path, Vector<uint8_t> bytes) {
        IntrusivePtr<HeightMapResource> resource = New<HeightMapResource>();
        resource->MarkLoaded(path);
        resource->_bytes = std::move(bytes);
        return resource;
    }

    IntrusivePtr<HeightMapResource> HeightMapResource::CreateFailed(PoolString path) {
        return MakeFailed<HeightMapResource>(path);
    }

    uint64_t HeightMapResource::GetMemoryUsage() const {
        return sizeof(HeightMapResource) + _bytes.capacity();
    }

    PoolString HeightMapResource::GetTypeName() const {
        return "HeightMapResource"_intern;
    }

}  // namespace BECore
