#include <BECore/Resource/ResourceCache.h>

namespace BECore {

    IntrusivePtr<IResource> ResourceCache::Get(PoolString path) const {
        SharedLock lock(_mutex);
        auto it = _cache.Find(path);
        if (it != _cache.end()) {
            return it->second;
        }
        return IntrusivePtr<IResource>();
    }

    void ResourceCache::Put(PoolString path, IntrusivePtr<IResource> resource) {
        UniqueLock lock(_mutex);
        _cache[path] = std::move(resource);
    }

    bool ResourceCache::Contains(PoolString path) const {
        SharedLock lock(_mutex);
        return _cache.Find(path) != _cache.end();
    }

    bool ResourceCache::Holds(PoolString path, const IResource* resource) const {
        SharedLock lock(_mutex);
        const auto it = _cache.Find(path);
        return it != _cache.end() && it->second.Get() == resource;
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

    bool ResourceCache::RemoveIfUnused(PoolString path) {
        UniqueLock lock(_mutex);
        const auto it = _cache.find(path);
        if (it == _cache.end() || (it->second && it->second->GetRefCount() != 1)) {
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
        for (const auto& [path, resource] : _cache) {
            if (resource) {
                visit(path, *resource);
            }
        }
    }

    size_t ResourceCache::RemoveUnused() {
        UniqueLock lock(_mutex);
        size_t removed = 0;
        for (auto it = _cache.begin(); it != _cache.end();) {
            if (!it->second || it->second->GetRefCount() == 1) {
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
        for (const auto& [path, resource] : _cache) {
            if (resource) {
                total += resource->GetMemoryUsage();
            }
        }
        return total;
    }

    size_t ResourceCache::GetCount() const {
        SharedLock lock(_mutex);
        return _cache.size();
    }

}  // namespace BECore
