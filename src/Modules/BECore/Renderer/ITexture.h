#pragma once

#include <BECore/PoolString/StaticPoolString.h>
#include <BECore/Resource/IResource.h>
#include <cstdint>

namespace BECore {

    /// The path a texture reports when it was made from pixels in memory and no file sits behind it.
    struct TexturePaths {
        static constexpr auto memory = "<memory>"_intern;
    };

    class ITexture : public IResource {
        BE_CLASS(ITexture, FACTORY_BASE)
    public:
        ~ITexture() override = default;

        [[nodiscard]] virtual float GetWidth() const = 0;
        [[nodiscard]] virtual float GetHeight() const = 0;

        /// The levels of the mip chain the texture has, level 0 included: 1 for a texture without one
        [[nodiscard]] virtual uint32_t GetMipLevelCount() const {
            return 1;
        }

        [[nodiscard]] virtual void* GetNativeHandle() const = 0;

        /// Gives this texture the picture of @p fresh, so that every holder of this object draws it: the GPU objects, size, levels and
        /// state change places. @p fresh leaves with the old ones, and the caller keeps it until no frame draws from them.
        /// @return False, and nothing changed, unless @p fresh is a Loaded texture of the same class
        virtual bool TakeContent(ITexture& /*fresh*/) {
            return false;
        }
    };

}  // namespace BECore
