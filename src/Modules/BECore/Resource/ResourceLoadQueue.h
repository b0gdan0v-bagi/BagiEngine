#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/PoolString/PoolStringMap.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/RefCounted/RefCounted.h>
#include <BECore/Resource/IResourceLoadJob.h>
#include <BECore/Resource/LoadStats.h>
#include <BECore/Resource/ResourceCache.h>
#include <BECore/Resource/ResourceRequest.h>
#include <BECore/Threading/Mutex.h>
#include <BECore/Types/Fifo.h>
#include <BECore/Types/Types.h>
#include <TaskSystem/Task.h>
#include <cstddef>

namespace BECore {

    /**
     * @brief The background loads of a ResourceManager, from the request to the delivery into its cache. Main thread only.
     *
     * A load is queued, decoded on the task pool and finished by Update(). At most kMaxInFlight are decoding or decoded and not
     * finished, which bounds the memory the decoded data holds; the rest wait in the order they were asked. A job on the pool may refer to
     * its loader, so the manager must not die while one decodes: the engine's outlives the pool.
     */
    class ResourceLoadQueue {
    public:
        static constexpr size_t kMaxInFlight = 4;

        /// Every load a job ran is noted in @p stats
        ResourceLoadQueue(ResourceCache& cache, LoadStats& stats);
        ~ResourceLoadQueue() = default;

        ResourceLoadQueue(const ResourceLoadQueue&) = delete;
        ResourceLoadQueue& operator=(const ResourceLoadQueue&) = delete;

        /// The request of @p path: ready at once when the cache holds it, the pending one, or a new load by @p loader (null: failed).
        /// @p interest is noted on the request: a Group one is one group more
        [[nodiscard]] IntrusivePtr<ResourceRequest> Add(PoolString path, IResourceLoader* loader, LoadInterest interest);

        /// Cancels the queued loads nobody wants any more; one already decoding is dropped by Update() instead of finished
        void DropUnwanted();

        /// Finishes decoded loads in arrival order until their upload bytes pass @p uploadBudget (one upload at least), then starts queued ones
        void Update(size_t uploadBudget);

        /// The pending load of @p path decodes the file again before it delivers: it may have read the file before a change of it
        void Reread(PoolString path);

        /// Reread() of every pending load at @p folder or below it
        void RereadBelow(StringView folder);

        /// Whether a pending load of @p path will put a texture into the cache
        [[nodiscard]] bool IsTexturePending(PoolString path) const;

        /// The pending load of @p path still answers its requests, but its result stays out of the cache
        void Detach(PoolString path);

        void DetachAll();

        /// Loads that have not been delivered
        [[nodiscard]] size_t GetPendingCount() const {
            return _queued.size() + _inFlight;
        }

        /// Those of them that are decoded and wait for Update()
        [[nodiscard]] size_t GetDecodedCount() const;

    private:
        struct Decoded {
            IntrusivePtr<ResourceRequest> request;
            UniquePtr<IResourceLoadJob> job;
            double decodeMs = 0.0;
        };

        /// Where the pool tasks leave their jobs; shared with them, so a late one never writes into a destroyed queue
        struct Mailbox : RefCountedAtomic {
            mutable Mutex mutex{BE_LOCK_SITE("Resource loads")};
            Fifo<Decoded> decoded;
        };

        static Task<void> DecodeInBackground(IntrusivePtr<Mailbox> mailbox, IntrusivePtr<ResourceRequest> request, UniquePtr<IResourceLoadJob> job);

        static void Note(ResourceRequest& request, LoadInterest interest);
        void Forget(const ResourceRequest& request);
        void Dispatch();
        void Finish(Decoded load, IntrusivePtr<IResource> cached);
        void Deliver(ResourceRequest& request, IntrusivePtr<IResource> resource);

        ResourceCache& _cache;
        LoadStats& _stats;
        IntrusivePtr<Mailbox> _mailbox;
        UnorderedPoolMap<IntrusivePtr<ResourceRequest>> _pending;  // what a new request of a path joins
        Fifo<IntrusivePtr<ResourceRequest>> _queued;
        Fifo<Decoded> _ready;
        size_t _inFlight = 0;
    };

}  // namespace BECore
