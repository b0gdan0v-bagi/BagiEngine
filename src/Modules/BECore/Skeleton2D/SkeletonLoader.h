#pragma once

#include <BECore/Resource/IResourceLoader.h>
#include <BECore/Skeleton2D/SkeletonData.h>
#include <expected>

namespace BECore {

    class IDeserializer;
    class SkeletonResource;

    /// Name of the object a skeleton file holds: `<root><skeleton ...>` in XML, the same object in a binary file
    inline constexpr StringView kSkeletonRootName = "skeleton";

    /**
     * @brief Reads the root skeleton of an opened file and validates it (`ValidateSkeleton`): a skeleton that comes out is whole.
     *
     * The error is one short sentence: the first finding of the deserializer (a value it could not read) or the first fault of the validator.
     * Pure, so the fuzz target and the loader share it.
     */
    [[nodiscard]] std::expected<SkeletonData, String> ReadSkeletonData(IDeserializer& deserializer);

    /**
     * @brief Loads .skeleton.xml and .skeleton.bin files into SkeletonResource resources.
     *
     * CPU only, so it may run on a pool thread (`LoadAsync`). A file that does not read or does not validate is a Failed resource and one
     * log line. The longest suffix wins (`ResourceManager::FindLoaderForPath`), so `XmlResourceLoader` does not take a `.skeleton.xml`.
     */
    class SkeletonLoader : public IResourceLoader {
        BE_CLASS(SkeletonLoader)
    public:
        SkeletonLoader() = default;
        ~SkeletonLoader() override = default;

        bool CanLoad(StringView extension) const override;
        Task<IntrusivePtr<IResource>> LoadAsync(PoolString path) override;
        IntrusivePtr<IResource> LoadSync(PoolString path) override;

        bool LoadsOnAnyThread() const override {
            return true;
        }

    private:
        IntrusivePtr<SkeletonResource> LoadInternal(PoolString path);
    };

}  // namespace BECore
