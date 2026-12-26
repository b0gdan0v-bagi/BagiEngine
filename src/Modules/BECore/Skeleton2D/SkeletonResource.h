#pragma once

#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Resource/IResource.h>
#include <BECore/Skeleton2D/SkeletonData.h>

namespace BECore {

    /**
     * @brief A skeleton file read into memory and validated (SkeletonLoader: .skeleton.xml, .skeleton.bin).
     *
     * Immutable once made, so the pool thread that loads it and its readers never race. `Create` takes data that passed `ValidateSkeleton`;
     * a skeleton that failed to load is Failed with no content.
     */
    class SkeletonResource : public IResource {
        BE_CLASS(SkeletonResource)
    public:
        SkeletonResource() = default;
        ~SkeletonResource() override = default;

        [[nodiscard]] static IntrusivePtr<SkeletonResource> Create(PoolString path, SkeletonData data);
        [[nodiscard]] static IntrusivePtr<SkeletonResource> CreateFailed(PoolString path);

        ResourceState GetState() const override;
        PoolString GetPath() const override;
        uint64_t GetMemoryUsage() const override;
        PoolString GetTypeName() const override;
        /// The files of the sprites of its skins, which the first component that shows it loads
        void CollectAssets(Vector<PoolString>& assets) const override;

        /// Empty for a failed skeleton
        [[nodiscard]] const SkeletonData& GetData() const {
            return _data;
        }

    private:
        PoolString _path;
        ResourceState _state = ResourceState::Unloaded;
        SkeletonData _data;
    };

}  // namespace BECore
