#include <BECore/Assert/AssertMacros.h>
#include <BECore/Memory/ConcurrentBlockPool.h>
#include <BECore/Memory/Immortal.h>
#include <Events/SubscriptionHolder.h>

namespace BECore {

    namespace {

        /// Any thread may hold subscriptions, and a holder may be a static that dies after this file's: BE_POOLED's choices (Pooled.h)
        ConcurrentBlockPool& PoolOfLinks(size_t size) {
            static Immortal<ConcurrentBlockPool> pool("SubscriptionHolder::Links", size, alignof(void*));
            return pool.value;
        }

    }  // namespace

    void* SubscriptionHolder::Links::operator new(size_t size) {
        return PoolOfLinks(size).Allocate();
    }

    void SubscriptionHolder::Links::operator delete(void* block) {
        PoolOfLinks(sizeof(Links)).Deallocate(block);
    }

}  // namespace BECore
