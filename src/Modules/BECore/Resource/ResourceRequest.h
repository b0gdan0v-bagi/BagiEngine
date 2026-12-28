#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/RefCounted/RefCounted.h>
#include <BECore/Resource/IResource.h>
#include <BECore/Resource/ResourceHandle.h>
#include <BECore/Utils/EnumUtils.h>
#include <concepts>
#include <cstdint>
#include <utility>

namespace BECore {

    class IResourceLoader;

    /// Who asks for a load: a direct caller of ResourceManager::Request, or an asset group
    CORE_ENUM(LoadInterest, uint8_t, Direct, Group)

    /**
     * @brief One background load, shared by everybody who asked for the path (ResourceManager::Request, an asset group) while it was on the way.
     *
     * Read on the main thread only. Its state leaves Loading once, for Loaded or Failed, inside ResourceManager::Update (or is so from
     * the start). The count is atomic because the pool task that decodes it holds a reference.
     */
    class ResourceRequest : public RefCountedAtomic {
    public:
        explicit ResourceRequest(PoolString path) : _path(path) {}

        [[nodiscard]] PoolString GetPath() const {
            return _path;
        }

        [[nodiscard]] ResourceState GetState() const {
            return _state;
        }

        /// Null unless the state is Loaded
        [[nodiscard]] const IntrusivePtr<IResource>& GetResource() const {
            return _resource;
        }

    private:
        friend class AssetGroup;
        friend class ResourceLoadQueue;

        /// False once every group that asked for it let go and nobody asked directly: a pending load is then dropped
        [[nodiscard]] bool IsWanted() const {
            return _direct || _groups > 0;
        }

        PoolString _path;
        IntrusivePtr<IResource> _resource;
        IResourceLoader* _loader = nullptr;
        ResourceState _state = ResourceState::Loading;
        uint32_t _groups = 0;      // the asset groups that hold it
        bool _direct = false;      // a direct request's load goes on even when its handles are gone
        bool _cacheResult = true;  // false once the path was evicted while this load was pending
        bool _stale = false;       // the file changed after this load's job was made
    };

    /**
     * @brief Typed view of a ResourceRequest: what a caller of ResourceManager::Request keeps and asks each frame.
     *
     * A default-made handle is neither loading, ready nor failed. A resource that is not a T reads as failed.
     */
    template <typename T>
    requires std::derived_from<T, IResource> class AsyncHandle {
    public:
        AsyncHandle() = default;

        explicit AsyncHandle(IntrusivePtr<ResourceRequest> request) : _request(std::move(request)) {}

        /// The same request read as a resource of the class @p U: Get() is null when the resource is none
        template <std::derived_from<IResource> U>
        [[nodiscard]] AsyncHandle<U> As() const {
            return AsyncHandle<U>(_request);
        }

        [[nodiscard]] bool IsLoading() const noexcept {
            return _request && _request->GetState() == ResourceState::Loading;
        }

        /// Whether it asks for anything: false for a default-made handle and after Reset(). Costs no look at the request
        [[nodiscard]] bool HasRequest() const noexcept {
            return static_cast<bool>(_request);
        }

        [[nodiscard]] bool IsReady() const {
            return Get() != nullptr;
        }

        [[nodiscard]] bool IsFailed() const {
            return _request && !IsLoading() && !IsReady();
        }

        /// The resource, null until it is ready
        [[nodiscard]] T* Get() const {
            return _request ? dynamic_cast<T*>(_request->GetResource().Get()) : nullptr;
        }

        /// Empty until the resource is ready
        [[nodiscard]] ResourceHandle<T> GetHandle() const {
            return ResourceHandle<T>(IntrusivePtr<T>(Get()));
        }

        /// The resource, or @p fallback until it is ready and after a failure
        [[deprecated("unused by the engine, removed in the next major release")]] [[nodiscard]] T* GetOr(T* fallback) const {
            T* resource = Get();
            return resource ? resource : fallback;
        }

        /// Drops the interest; the load goes on and fills the cache
        void Reset() noexcept {
            _request.Reset();
        }

    private:
        IntrusivePtr<ResourceRequest> _request;
    };

}  // namespace BECore
