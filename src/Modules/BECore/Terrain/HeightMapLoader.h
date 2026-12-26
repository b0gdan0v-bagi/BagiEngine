#pragma once

#include <BECore/Resource/IResourceLoader.h>
#include <BECore/Terrain/HeightField.h>
#include <BECore/Types/Types.h>
#include <cstddef>
#include <cstdint>

namespace BECore {

    class HeightMapResource;

    inline constexpr StringView kHeightMapFileSuffix = ".r16";

    /// The bytes of the largest height field; a larger file is refused before it is read
    inline constexpr size_t kMaxHeightMapBytes = size_t{kMaxHeightFieldSide} * kMaxHeightFieldSide * sizeof(uint16_t);

    /// Loads `.r16` files into HeightMapResource: reads the bytes and no more, so LoadAsync() runs on a pool thread
    class HeightMapLoader : public IResourceLoader {
        BE_CLASS(HeightMapLoader)
    public:
        HeightMapLoader() = default;
        ~HeightMapLoader() override = default;

        bool CanLoad(StringView extension) const override;
        Task<IntrusivePtr<IResource>> LoadAsync(PoolString path) override;
        IntrusivePtr<IResource> LoadSync(PoolString path) override;

        bool LoadsOnAnyThread() const override {
            return true;
        }

    private:
        static IntrusivePtr<HeightMapResource> LoadInternal(PoolString path);
    };

}  // namespace BECore
