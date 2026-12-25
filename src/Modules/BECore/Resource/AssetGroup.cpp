#include "AssetGroup.h"

#include <BECore/Memory/MemTag.h>
#include <BECore/Resource/ResourceManager.h>

namespace BECore {

    void AssetGroup::Add(StringView path) {
        BE_MEM_TAG(Resource);
        const PoolString key = PoolString::Intern(path);
        if (_items.Find(key) != _items.end()) {
            return;
        }
        IntrusivePtr<ResourceRequest> request = _manager.RequestResource(key, LoadInterest::Group);
        _items[key] = std::move(request);
    }

    void AssetGroup::Add(Span<const PoolString> paths) {
        for (const PoolString path : paths) {
            Add(path.ToStringView());
        }
    }

    float AssetGroup::GetProgress() const {
        if (_items.empty()) {
            return 1.0f;
        }
        return static_cast<float>(_items.size() - Count(ResourceState::Loading)) / static_cast<float>(_items.size());
    }

    void AssetGroup::ForEachLoaded(FunctionRef<void(PoolString path, const IResource& resource)> visit) const {
        for (const auto& [path, request] : _items) {
            if (const IntrusivePtr<IResource>& resource = request->GetResource()) {
                visit(path, *resource);
            }
        }
    }

    uint64_t AssetGroup::GetMemoryUsage() const {
        uint64_t total = 0;
        for (const auto& [path, request] : _items) {
            if (const IntrusivePtr<IResource>& resource = request->GetResource()) {
                total += resource->GetMemoryUsage();
            }
        }
        return total;
    }

    void AssetGroup::Release(Vector<IntrusivePtr<ResourceRequest>>& released) {
        released.reserve(released.size() + _items.size());
        for (auto& [path, request] : _items) {
            --request->_groups;
            released.push_back(std::move(request));
        }
        _items.clear();
    }

    size_t AssetGroup::Count(ResourceState state) const {
        size_t count = 0;
        for (const auto& [path, request] : _items) {
            if (request->GetState() == state) {
                ++count;
            }
        }
        return count;
    }

}  // namespace BECore
