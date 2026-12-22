#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/PoolString/PoolStringMap.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Resource/IResource.h>
#include <BECore/Threading/LockGuards.h>
#include <BECore/Threading/SharedMutex.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/FunctionRef.h>
#include <atomic>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <utility>

namespace BECore {

    /**
     * @brief Thread-safe cache of loaded resources by virtual path (shared lock for reads, exclusive for writes).
     *
     * Nothing is evicted by itself: a resource stays until Remove(), Clear(), a trim or shutdown. Every Get() and store counts as a use,
     * which orders TakeLeastRecentlyUsed().
     */
    class ResourceCache {
    public:
        ResourceCache() = default;
        ~ResourceCache() = default;

        // The mutex can be neither copied nor moved.
        ResourceCache(const ResourceCache&) = delete;
        ResourceCache& operator=(const ResourceCache&) = delete;
        ResourceCache(ResourceCache&&) = delete;
        ResourceCache& operator=(ResourceCache&&) = delete;

        /** @return The cached resource, or nullptr. */
        IntrusivePtr<IResource> Get(PoolString path) const;

        /** @brief Replaces an entry of the same path. */
        void Put(PoolString path, IntrusivePtr<IResource> resource);

        /**
         * @brief Keeps the resource of @p path when it is a TResource, else stores @p resource as Put does
         *
         * One exclusive lock for both: of the loads of a path that overlap, the first to arrive wins and the others hand it out.
         * @return What the path holds after the call
         */
        template <std::derived_from<IResource> TResource>
        IntrusivePtr<IResource> GetOrPut(PoolString path, IntrusivePtr<IResource> resource) {
            UniqueLock lock(_mutex);
            Entry& entry = _cache[path];
            if (!dynamic_cast<TResource*>(entry.resource.Get())) {
                Store(entry, std::move(resource));
            } else {
                Touch(entry);
            }
            return entry.resource;
        }

        bool Contains(PoolString path) const;

        /**
         * @return Whether the cache holds exactly @p resource under @p path: false after Remove (an Evict) or a load that replaced it, so a
         * panel that kept a handle knows to load the path again
         */
        bool Holds(PoolString path, const IResource* resource) const;

        /** @return Whether there was an entry; a handle already given out keeps its resource alive. */
        bool Remove(PoolString path);

        void Clear();

        /// Calls @p visit for every cached resource under the shared lock: @p visit must not call into the cache
        void ForEach(FunctionRef<void(PoolString path, IResource& resource)> visit) const;

        /// Whether only the cache holds the resource of @p path, so that dropping the entry destroys it
        [[nodiscard]] bool IsUnused(PoolString path) const;

        /// Whether IsUnused() is true of any path
        [[nodiscard]] bool HasUnused() const;

        /// Remove() of a path whose resource only the cache holds
        bool RemoveIfUnused(PoolString path);

        /// Drops every resource that only the cache holds (its count is 1 under the exclusive lock, so no reader can take it meanwhile)
        /// @return How many were dropped
        size_t RemoveUnused();

        /**
         * @brief Moves resources only the cache holds into @p taken, least recently used first, until the rest is within @p budgetBytes
         *
         * The caller drops them, outside the lock and when the GPU no longer reads them.
         * @return The sum of GetMemoryUsage() over what stays: above the budget when everything left is held
         */
        uint64_t TakeLeastRecentlyUsed(uint64_t budgetBytes, Vector<IntrusivePtr<IResource>>& taken);

        /// Grows with every store, so a trim knows whether there is anything new to weigh
        [[nodiscard]] uint64_t GetStoreCount() const {
            return _stores.load(std::memory_order_relaxed);
        }

        /** @return The sum of GetMemoryUsage() over the cached resources. */
        uint64_t GetTotalMemoryUsage() const;

        size_t GetCount() const;

    private:
        struct Entry {
            IntrusivePtr<IResource> resource;
            // Written through atomic_ref: readers under the shared lock stamp it side by side
            alignas(std::atomic_ref<uint64_t>::required_alignment) mutable uint64_t lastUse = 0;
        };

        void Touch(const Entry& entry) const {
            std::atomic_ref<uint64_t>(entry.lastUse).store(_uses.fetch_add(1, std::memory_order_relaxed) + 1, std::memory_order_relaxed);
        }

        void Store(Entry& entry, IntrusivePtr<IResource> resource) {
            entry.resource = std::move(resource);
            Touch(entry);
            _stores.fetch_add(1, std::memory_order_relaxed);
        }

        mutable SharedMutex _mutex{BE_LOCK_SITE("Resource cache")};
        UnorderedPoolMap<Entry> _cache;
        mutable std::atomic<uint64_t> _uses{0};
        std::atomic<uint64_t> _stores{0};
    };

}  // namespace BECore
