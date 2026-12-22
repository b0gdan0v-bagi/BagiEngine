#include <BECore/Resource/ResourceCache.h>
#include <EASTL/sort.h>

namespace BECore {

    IntrusivePtr<IResource> ResourceCache::Get(PoolString path) const {
        SharedLock lock(_mutex);
        auto it = _cache.Find(path);
        if (it != _cache.end()) {
            Touch(it->second);
            return it->second.resource;
        }
        return IntrusivePtr<IResource>();
    }

    void ResourceCache::Put(PoolString path, IntrusivePtr<IResource> resource) {
        UniqueLock lock(_mutex);
        Store(_cache[path], std::move(resource));
    }

    bool ResourceCache::Contains(PoolString path) const {
        SharedLock lock(_mutex);
        return _cache.Find(path) != _cache.end();
    }

    bool ResourceCache::Holds(PoolString path, const IResource* resource) const {
        SharedLock lock(_mutex);
        const auto it = _cache.Find(path);
        return it != _cache.end() && it->second.resource.Get() == resource;
    }

    bool ResourceCache::Remove(PoolString path) {
        UniqueLock lock(_mutex);
        auto it = _cache.find(path);
        if (it == _cache.end()) {
            return false;
        }
        _cache.erase(it);
        return true;
    }

    bool ResourceCache::IsUnused(PoolString path) const {
        SharedLock lock(_mutex);
        const auto it = _cache.Find(path);
        return it != _cache.end() && it->second.resource && it->second.resource->GetRefCount() == 1;
    }

    bool ResourceCache::HasUnused() const {
        SharedLock lock(_mutex);
        for (const auto& [path, entry] : _cache) {
            if (entry.resource && entry.resource->GetRefCount() == 1) {
                return true;
            }
        }
        return false;
    }

    bool ResourceCache::RemoveIfUnused(PoolString path) {
        UniqueLock lock(_mutex);
        const auto it = _cache.find(path);
        if (it == _cache.end() || (it->second.resource && it->second.resource->GetRefCount() != 1)) {
            return false;
        }
        _cache.erase(it);
        return true;
    }

    void ResourceCache::Clear() {
        UniqueLock lock(_mutex);
        _cache.clear();
    }

    void ResourceCache::ForEach(FunctionRef<void(PoolString path, IResource& resource)> visit) const {
        SharedLock lock(_mutex);
        for (const auto& [path, entry] : _cache) {
            if (entry.resource) {
                visit(path, *entry.resource);
            }
        }
    }

    size_t ResourceCache::RemoveUnused() {
        UniqueLock lock(_mutex);
        size_t removed = 0;
        for (auto it = _cache.begin(); it != _cache.end();) {
            if (!it->second.resource || it->second.resource->GetRefCount() == 1) {
                it = _cache.erase(it);
                ++removed;
            } else {
                ++it;
            }
        }
        return removed;
    }

    uint64_t ResourceCache::GetTotalMemoryUsage() const {
        SharedLock lock(_mutex);
        uint64_t total = 0;
        for (const auto& [path, entry] : _cache) {
            if (entry.resource) {
                total += entry.resource->GetMemoryUsage();
            }
        }
        return total;
    }

    uint64_t ResourceCache::TakeLeastRecentlyUsed(uint64_t budgetBytes, Vector<IntrusivePtr<IResource>>& taken) {
        struct Unused {
            uint64_t lastUse;
            uint64_t bytes;
            PoolString path;
        };

        UniqueLock lock(_mutex);
        uint64_t total = 0;
        Vector<Unused> unused;
        for (const auto& [path, entry] : _cache) {
            const uint64_t bytes = entry.resource ? entry.resource->GetMemoryUsage() : 0;
            total += bytes;
            // A count of 1 under the exclusive lock: no reader can take it meanwhile
            if (entry.resource && entry.resource->GetRefCount() == 1) {
                unused.push_back({entry.lastUse, bytes, path});
            }
        }
        if (total <= budgetBytes) {
            return total;
        }

        eastl::sort(unused.begin(), unused.end(), [](const Unused& a, const Unused& b) { return a.lastUse < b.lastUse; });
        for (const Unused& candidate : unused) {
            const auto it = _cache.find(candidate.path);
            taken.push_back(std::move(it->second.resource));
            _cache.erase(it);
            total -= candidate.bytes;
            if (total <= budgetBytes) {
                break;
            }
        }
        return total;
    }

    size_t ResourceCache::GetCount() const {
        SharedLock lock(_mutex);
        return _cache.size();
    }

}  // namespace BECore
