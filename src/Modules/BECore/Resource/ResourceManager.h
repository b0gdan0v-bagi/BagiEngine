#pragma once

#include <BECore/Format/Format.h>
#include <BECore/Logger/Logger.h>
#include <BECore/Memory/MemTag.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/Profiler/ProfilerClock.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Reflection/ClassMeta.h>
#include <BECore/Reflection/OpenDeserializer.h>
#include <BECore/Reflection/TypeTraits.h>
#include <BECore/Resource/AssetGroup.h>
#include <BECore/Resource/AssetParts.h>
#include <BECore/Resource/AssetSettings.h>
#include <BECore/Resource/IResource.h>
#include <BECore/Resource/IResourceLoader.h>
#include <BECore/Resource/LoadStats.h>
#include <BECore/Resource/ResourceCache.h>
#include <BECore/Resource/ResourceHandle.h>
#include <BECore/Resource/ResourceLoadQueue.h>
#include <BECore/Resource/ResourceRequest.h>
#include <BECore/Resource/XmlResource.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/FunctionRef.h>
#include <TaskSystem/Awaitables.h>
#include <TaskSystem/Task.h>
#include <concepts>
#include <expected>

namespace BECore {

    /**
     * @brief Loads resources through the registered loaders and caches them by path.
     *
     * Reached through CoreManager::GetResourceManager(). Loaders are registered at startup, before any load.
     */
    class ResourceManager {
    public:
        ResourceManager() = default;
        ~ResourceManager() = default;

        ResourceManager(const ResourceManager&) = delete;
        ResourceManager& operator=(const ResourceManager&) = delete;
        ResourceManager(ResourceManager&&) = delete;
        ResourceManager& operator=(ResourceManager&&) = delete;

        /** @brief Creates and registers every loader in AbstractFactory<IResourceLoader> and reads the asset settings; call once at startup. */
        void Initialize();

        /**
         * @brief Returns the cached resource or loads it through the loader of the path.
         *
         * A cached resource of another type than T is loaded again and replaces the cached one.
         * Loads of one path that overlap hand out one object, the first one stored.
         * The handle is empty when no loader accepts the path, the load fails or the result is not a T.
         * The path is copied before the call returns: the task starts later, when the caller's string may be gone.
         */
        template <typename T>
        requires std::derived_from<T, IResource> Task<ResourceHandle<T>> LoadAsync(StringView path) {
            return LoadOwnedPathAsync<T>(String(path));
        }

        /** @brief The blocking form of LoadAsync, with the same cache and failure rules. */
        template <typename T>
        requires std::derived_from<T, IResource> ResourceHandle<T> Load(StringView path);

        /**
         * @brief Loads @p path in the background: the handle is ready in a later frame, after Update(), or at once for a cached resource.
         *
         * Main thread only. Does not wait and uploads nothing itself. A cached resource is taken as it is: unlike Load, one that is not a T
         * is not loaded again, the handle reads as failed. A failure is logged once, when it happens.
         */
        template <typename T>
        requires std::derived_from<T, IResource> AsyncHandle<T> Request(StringView path) {
            return AsyncHandle<T>(RequestResource(PoolString::Intern(path), LoadInterest::Direct));
        }

        /// The group of @p name, made empty on first use; main thread only
        AssetGroup& GetGroup(PoolString name);

        /// Calls @p visit for every group that holds something, in no order; main thread only, @p visit must not add or release
        void ForEachGroup(FunctionRef<void(const AssetGroup&)> visit) const;

        /**
         * @brief Empties the group of @p name; the next Update() frees what nothing else holds. Main thread only, callable in any part of a frame.
         *
         * What a handle or another group holds stays. A load still on the way that nothing else asked for is cancelled.
         */
        void ReleaseGroup(PoolString name);

        /**
         * @brief Frees what released groups and reloaded textures held and delivers the decoded requests, within the upload budget of the settings
         *
         * Then drops the least recently used unheld resources while the cache is over the budget of the settings. CoreManager calls it once a
         * frame, before anything draws; main thread only. Waits for the GPU before it frees.
         */
        void Update();

        /// Update()'s freeing of what released groups and reloaded textures held, for a caller that cannot leave it to the next frame: after a
        /// device reset a texture destroyed late may take a new one of the same name with it. Waits for the GPU; main thread only
        void FreeReleased();

        /// Requests not delivered yet: 0 says everything asked for is ready or failed
        [[nodiscard]] size_t GetPendingCount() const {
            return _loads.GetPendingCount();
        }

        /// Those of them that are decoded and wait for Update()
        [[nodiscard]] size_t GetDecodedCount() const {
            return _loads.GetDecodedCount();
        }

        [[nodiscard]] const AssetSettings& GetSettings() const {
            return _settings;
        }

        /// The budget of the settings in bytes, 0 when there is none
        [[nodiscard]] uint64_t GetBudgetBytes() const;

        /// The loads this manager made, blocking and in the background
        [[nodiscard]] const LoadStats& GetLoadStats() const {
            return _stats;
        }

        /// A new budget applies at the next Update()
        void SetSettings(const AssetSettings& settings) {
            _settings = settings;
            _trimWanted = true;
        }

        /**
         * @brief Deserializes T from a file opened with OpenDeserializer() (the extension picks XML or binary).
         *
         * Not cached. A default-constructed T when the file does not open. The path is copied before the call returns.
         */
        template <HasReflection T>
        Task<T> LoadSerializedAsync(StringView path) {
            return LoadSerializedOwnedPathAsync<T>(String(path));
        }

        /** @brief The blocking form of LoadSerializedAsync. */
        template <HasReflection T>
        T LoadSerialized(StringView path);

        /**
         * @brief The object @p T of one part of an asset file (`gem.asset.xml`: `<sim>`, `<visual>`, `<editor>`), reading that part only
         *
         * The split file of the part is read when it is fresh (OpenAssetPart); no object of another part is created or filled, and a
         * reflected type the part does not allow is an error at its path and stays default. Empty when the file does not open or the
         * part or the object is absent; failures are logged like LoadSerialized.
         */
        template <HasReflection T>
        Optional<T> LoadSerializedPart(StringView path, AssetPurpose part);

        /// LoadSerializedPart on a background thread; the path is copied before the call returns
        template <HasReflection T>
        Task<Optional<T>> LoadSerializedPartAsync(StringView path, AssetPurpose part) {
            return LoadSerializedPartOwnedPathAsync<T>(String(path), part);
        }

        /** @brief Loaders are asked in registration order; a null loader is refused. */
        void RegisterLoader(IntrusivePtr<IResourceLoader> loader);

        // ClearCache(), TrimCache(), Evict() and Replace() call IRenderer::WaitIdle() before they destroy a resource, because a frame in
        // flight may still draw from it, and not when a handle keeps everything they drop. Main thread only.

        /// Releases every cached resource; a load still pending answers its handles without filling the cache
        void ClearCache();

        /// Drops the cached resources no handle holds any more, and then what only those held (low memory: `Lifecycle/AppLifecycle.h`);
        /// a resource in use stays
        /// @return How many were dropped
        size_t TrimCache();

        /**
         * @brief Drops one path from the cache, so the next Load reads the file again (a file rewritten on disk, a texture the editor no longer shows).
         *
         * A handle already given out keeps the old resource; whoever holds one loads the path again to see the new file. A request of the
         * path that is still pending answers its handles with what it reads and does not cache it. The data texture of the file
         * (DataTexturePath.h) goes with it.
         * @return Whether the path was cached, as either texture
         */
        bool Evict(StringView path);

        /**
         * @brief Evict() and put @p resource under @p path, for a caller that has read the new file itself
         *
         * As with Evict(), a handle already given out keeps the old resource.
         */
        void Replace(PoolString path, IntrusivePtr<IResource> resource);

        /**
         * @brief What the loader of @p path makes of the file as it is now, past the cache: nothing is stored, for a caller that judges the result before a Replace()
         *
         * Recorded in the load statistics like any load. Null when no loader takes the path or it gives nothing.
         */
        [[nodiscard]] IntrusivePtr<IResource> LoadUncached(PoolString path);

        /**
         * @brief Reads the file of a cached texture again into the same object, so that every holder of it shows the new picture
         *
         * A file has a colour texture and a data texture (DataTexturePath.h): the call with the file reloads both, with the key of the
         * data one that one alone.
         * What the object held before lives until the next Update(), because a draw of the running frame may name it. Main thread only.
         * @return False when the cache holds no texture of @p path, and nothing is loaded here: a request still on the way reads the file
         * again before it delivers. An error when the file does not load, and the old picture stays
         */
        std::expected<bool, String> ReloadTexture(PoolString path);

        /// Whether a load that is still pending will put a texture of @p path into the cache, its data texture included; main thread only
        [[nodiscard]] bool IsTexturePending(PoolString path) const;

        /// The pending loads at @p folder or below it read their files again before they deliver; main thread only
        void RereadPending(StringView folder) {
            _loads.RereadBelow(folder);
        }

        const ResourceCache& GetCache() const;

    private:
        // A coroutine's body runs only at its first resume, so these take the path by value and the public calls, which are
        // not coroutines, make the copy while the caller's string is still alive.
        template <typename T>
        requires std::derived_from<T, IResource> Task<ResourceHandle<T>> LoadOwnedPathAsync(String path);

        template <HasReflection T>
        Task<T> LoadSerializedOwnedPathAsync(String path);

        template <HasReflection T>
        Task<Optional<T>> LoadSerializedPartOwnedPathAsync(String path, AssetPurpose part);

        friend class AssetGroup;

        IntrusivePtr<ResourceRequest> RequestResource(PoolString path, LoadInterest interest);

        /// Evict() and ReloadTexture() of the one cache key @p key
        bool EvictKey(PoolString key);
        std::expected<bool, String> ReloadTextureKey(PoolString key);

        /// The handle of the cached resource, empty when there is none or it is not a T
        template <typename T>
        ResourceHandle<T> FindCached(PoolString path);

        /// The loader of @p path; a path no loader takes is logged and counted as a failed load
        IResourceLoader* FindLoaderOrReport(PoolString path);

        /// RecordLoad() and the log of a load that gave nothing
        /// @return Whether there is a resource
        bool RecordLoadResult(PoolString path, uint64_t startTicks, const IResource* resource);

        /// What a direct load does with what its loader gave: records it and caches it
        template <typename T>
        ResourceHandle<T> FinishLoad(PoolString path, uint64_t startTicks, IntrusivePtr<IResource> loaded);

        /// The object @p T where @p deserializer stands, empty when it is absent; logs what the reader found
        template <HasReflection T>
        static Optional<T> ReadObject(StringView path, IDeserializer& deserializer);

        /// Notes a load made by a direct call of a loader since @p startTicks, on the thread it ends on
        void RecordLoad(PoolString path, uint64_t startTicks, const IResource* resource);

        void SetFrameCounters() const;

        /// Whether the cache may have grown over the budget since the last trim
        [[nodiscard]] bool IsTrimDue() const;

        void TrimToBudget();

        IResourceLoader* FindLoader(StringView extension) const;

        /**
         * @brief The loader of the longest suffix of the file name that some loader accepts.
         *
         * "ui/hud.ui.xml" asks for ".ui.xml" first and ".xml" next, so a format inside XML files can have its own loader.
         */
        IResourceLoader* FindLoaderForPath(StringView path) const;

        template <HasReflection T>
        static Optional<T> ReadPartObject(StringView path, AssetPurpose part);

        ResourceCache _cache;
        LoadStats _stats;
        Vector<IntrusivePtr<IResourceLoader>> _loaders;
        AssetSettings _settings;
        UnorderedPoolMap<UniquePtr<AssetGroup>> _groups;
        Vector<IntrusivePtr<ResourceRequest>> _released;  // of released groups, until Update() can wait for the GPU
        Vector<IntrusivePtr<IResource>> _retired;         // with what reloaded textures held before, until Update() can wait for the GPU
        ResourceLoadQueue _loads{_cache, _stats};         // after the loaders: its jobs may refer to them
        uint64_t _trimmedStores = 0;                      // the cache's store count at the last trim
        bool _trimWanted = false;                         // a release or new settings, which no store tells
        bool _overBudgetReported = false;                 // one warning until what is held fits again
    };

    template <typename T>
    ResourceHandle<T> ResourceManager::FindCached(PoolString path) {
        const IntrusivePtr<IResource> cached = _cache.Get(path);
        return ResourceHandle<T>(IntrusivePtr<T>(dynamic_cast<T*>(cached.Get())));
    }

    template <typename T>
    ResourceHandle<T> ResourceManager::FinishLoad(PoolString path, uint64_t startTicks, IntrusivePtr<IResource> loaded) {
        if (!RecordLoadResult(path, startTicks, loaded.Get())) {
            return ResourceHandle<T>();
        }

        const IntrusivePtr<IResource> resource = _cache.GetOrPut<T>(path, std::move(loaded));

        if (auto typed = dynamic_cast<T*>(resource.Get())) {
            return ResourceHandle<T>(IntrusivePtr<T>(typed));
        }

        LOG_ERROR("Resource type mismatch: {}", path.ToStringView());
        return ResourceHandle<T>();
    }

    template <typename T>
    requires std::derived_from<T, IResource> Task<ResourceHandle<T>> ResourceManager::LoadOwnedPathAsync(String path) {
        PoolString pathKey = PoolString::Intern(path);

        if (auto cached = FindCached<T>(pathKey)) {
            co_return cached;
        }

        auto* loader = FindLoaderOrReport(pathKey);
        if (!loader) {
            co_return ResourceHandle<T>();
        }

        const uint64_t start = ProfilerClock::Now();
        auto result = co_await loader->LoadAsync(pathKey);
        co_return FinishLoad<T>(pathKey, start, result.has_value() ? std::move(result.value()) : IntrusivePtr<IResource>());
    }

    template <typename T>
    requires std::derived_from<T, IResource> ResourceHandle<T> ResourceManager::Load(StringView path) {
        BE_MEM_TAG(Resource);  // not in the coroutine forms: a tag belongs to the thread and a coroutine resumes on another
        PoolString pathKey = PoolString::Intern(path);

        if (auto cached = FindCached<T>(pathKey)) {
            return cached;
        }

        auto* loader = FindLoaderOrReport(pathKey);
        if (!loader) {
            return ResourceHandle<T>();
        }

        const uint64_t start = ProfilerClock::Now();
        return FinishLoad<T>(pathKey, start, loader->LoadSync(pathKey));
    }

    template <HasReflection T>
    Optional<T> ResourceManager::ReadObject(StringView path, IDeserializer& deserializer) {
        Optional<T> result;
        if (deserializer.BeginObject(ReflectionTraits<T>::name)) {
            result.emplace();
            result->Deserialize(deserializer);
            deserializer.EndObject();
        }
        LogDeserializeErrors(path, deserializer);
        return result;
    }

    template <HasReflection T>
    Task<T> ResourceManager::LoadSerializedOwnedPathAsync(String path) {
        co_await SwitchToBackground(TaskPriority::Normal, BE_TASK_LABEL("Load serialized resource"));
        co_return LoadSerialized<T>(path);
    }

    template <HasReflection T>
    T ResourceManager::LoadSerialized(StringView path) {
        auto opened = OpenDeserializer(path);
        if (!opened) {
            LOG_ERROR("Failed to load file for deserialization: {}", opened.error());
            return T{};
        }
        Optional<T> result = ReadObject<T>(path, **opened);
        return result ? std::move(*result) : T{};
    }

    template <HasReflection T>
    Optional<T> ResourceManager::ReadPartObject(StringView path, AssetPurpose part) {
        auto opened = OpenAssetPart(path, part);
        if (!opened) {
            LOG_ERROR("Failed to load file for deserialization: {}", opened.error());
            return {};
        }
        if (!*opened) {
            return {};
        }
        return ReadObject<T>(path, **opened);
    }

    template <HasReflection T>
    Task<Optional<T>> ResourceManager::LoadSerializedPartOwnedPathAsync(String path, AssetPurpose part) {
        co_await SwitchToBackground(TaskPriority::Normal, BE_TASK_LABEL("Load serialized part"));
        co_return ReadPartObject<T>(path, part);
    }

    template <HasReflection T>
    Optional<T> ResourceManager::LoadSerializedPart(StringView path, AssetPurpose part) {
        return ReadPartObject<T>(path, part);
    }

}  // namespace BECore
