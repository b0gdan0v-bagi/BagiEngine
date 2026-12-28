#include "SpriteTextureCache.h"

#include <BECore/GameManager/CoreManager.h>
#include <BECore/Renderer/IRenderer.h>
#include <BECore/Resource/ResourceManager.h>

namespace BECore {

    namespace {

        /// A texture the cache has dropped dies with its last handle, and a frame that drew it may still be in flight
        void Release(PoolString path, ResourceHandle<ITexture>& handle) {
            if (handle && IsEvictedHandle(CoreManager::GetResourceManager().GetCache(), path, handle.Get())) {
                if (const auto& renderer = CoreManager::GetRenderer()) {
                    renderer->WaitIdle();
                }
            }
            handle.Reset();
        }

    }  // namespace

    bool IsEvictedHandle(const ResourceCache& cache, PoolString path, const IResource* handle) {
        return handle != nullptr && !cache.Holds(path, handle);
    }

    const ITexture* SpriteTextureCache::Get(PoolString path) {
        if (path.Empty()) {
            return nullptr;
        }
        Slot& slot = _slots[path];
        slot.lastUse = ++_uses;
        if (slot.failed) {
            return nullptr;
        }
        if (!slot.handle || IsEvictedHandle(CoreManager::GetResourceManager().GetCache(), path, slot.handle.Get())) {
            Load(path, slot);
        }
        return slot.handle.Get();
    }

    void SpriteTextureCache::Load(PoolString path, Slot& slot) {
        Release(path, slot.handle);
        slot.loadStamp = ++_loads;
        slot.handle = CoreManager::GetResourceManager().Load<ITexture>(path.ToStringView());
        if (!slot.handle || slot.handle->GetState() != ResourceState::Loaded) {
            slot.handle.Reset();
            slot.failed = true;
        }
    }

    uint64_t SpriteTextureCache::GetLoadStamp(PoolString path) const {
        const auto found = _slots.find(path);
        return found != _slots.end() ? found->second.loadStamp : 0;
    }

    void SpriteTextureCache::ForgetFailed() {
        for (auto it = _slots.begin(); it != _slots.end();) {
            if (it->second.failed) {
                it = _slots.erase(it);
            } else {
                ++it;
            }
        }
    }

    void SpriteTextureCache::Trim() {
        const auto unused = [this](const Slot& slot) { return slot.handle && slot.lastUse <= _trimmedAt; };
        uint64_t bytes = 0;
        for (const auto& [path, slot] : _slots) {
            if (unused(slot)) {
                bytes += slot.handle->GetMemoryUsage();
            }
        }
        while (bytes > kKeptUnusedBytes) {
            auto oldest = _slots.end();
            for (auto it = _slots.begin(); it != _slots.end(); ++it) {
                if (unused(it->second) && (oldest == _slots.end() || it->second.lastUse < oldest->second.lastUse)) {
                    oldest = it;
                }
            }
            bytes -= oldest->second.handle->GetMemoryUsage();
            Release(oldest->first, oldest->second.handle);
            _slots.erase(oldest);
        }
        _trimmedAt = _uses;
    }

    void SpriteTextureCache::Clear() {
        for (auto& [path, slot] : _slots) {
            Release(path, slot.handle);
        }
        _slots.clear();
    }

}  // namespace BECore
