#pragma once

#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Scene/SceneSystem.h>
#include <BECore/Skeleton2D/SkeletonResource.h>
#include <BECore/Skeleton2D/SkeletonSprites.h>
#include <BECore/Types/Types.h>
#include <Events/SubscriptionHolder.h>
#include <cstdint>

namespace BECore {

    class Scene;

    /**
     * @brief The sprite sets of the skeletons of one scene: one `SkeletonSpriteSet` per resource, shared by every `SkeletonComponent` that plays it
     * (`Skeleton2D/CLAUDE.md`, "The component").
     *
     * The textures are GPU objects that must go before the renderer does, and components outlive it, so the set is kept here and released on
     * the application's clean-up (as `SceneSpatialSystem` does) rather than by the components. A set keeps its address while it is acquired.
     */
    class SkeletonSpriteSystem final : public SceneSystem, public SubscriptionHolder {
    public:
        explicit SkeletonSpriteSystem(Scene& scene);

        /// Keeps textures and sprite sets, no positions
        void OnOriginShift(const OriginShift& /*shift*/) override {}

        /// The set of @p resource, made and bound at the first call and counted; a component gives it back with `Release()`
        [[nodiscard]] SkeletonSpriteSet& Acquire(const IntrusivePtr<SkeletonResource>& resource);

        /// Drops one count of @p resource; the set goes with the last
        void Release(const SkeletonResource& resource);

        /**
         * @brief Binds every set again when the `TextureLibrary` changed since the last bind (`TextureLibrary::GetRevision()`)
         *
         * An integer compare in a steady frame. A texture the `ResourceManager` evicts is not noticed: the set holds its handle, so the picture stays.
         */
        void Refresh();

        /// Null for a resource nobody holds a set of
        [[nodiscard]] const SkeletonSpriteSet* FindSet(const SkeletonResource& resource) const;

        [[nodiscard]] size_t GetSetCount() const {
            return _entries.size();
        }

    private:
        struct Entry {
            IntrusivePtr<SkeletonResource> resource;  // held, so no other resource gets its address while it is the key
            UniquePtr<SkeletonSpriteSet> set;
            uint32_t holders = 0;
        };

        void BindAll();
        void OnApplicationCleanUp();

        Vector<Entry> _entries;
        uint32_t _boundRevision = 0;
        bool _isCleanedUp = false;  // the renderer is gone: nothing is bound again
    };

}  // namespace BECore
