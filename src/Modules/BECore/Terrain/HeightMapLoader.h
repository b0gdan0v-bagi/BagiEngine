#pragma once

#include <BECore/Resource/BackgroundResourceLoader.h>
#include <BECore/Terrain/HeightField.h>
#include <BECore/Types/Types.h>
#include <cstddef>
#include <cstdint>

namespace BECore {

    inline constexpr StringView kHeightMapFileSuffix = ".r16";

    /// The bytes of the largest height field; a larger file is refused before it is read
    inline constexpr size_t kMaxHeightMapBytes = size_t{kMaxHeightFieldSide} * kMaxHeightFieldSide * sizeof(uint16_t);

    /// Loads `.r16` files into HeightMapResource: reads the bytes and no more, so LoadAsync() runs on a pool thread
    class HeightMapLoader : public BackgroundResourceLoader {
        BE_CLASS(HeightMapLoader)
    public:
        HeightMapLoader();
        ~HeightMapLoader() override = default;

        bool CanLoad(StringView extension) const override;

    private:
        IntrusivePtr<IResource> Load(PoolString path) override;
    };

}  // namespace BECore
