#pragma once

#include <BECore/Math/Rect.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/Renderer/ITexture.h>
#include <BECore/Renderer/TexelContent.h>
#include <BECore/Resource/ResourceHandle.h>
#include <BECore/Types/Types.h>

namespace BECore {

    /// A picture a 3D surface shows: a texture and the part of it, in UV units
    struct SurfacePicture {
        ResourceHandle<ITexture> texture;
        Rect uvRect{0.0f, 0.0f, 1.0f, 1.0f};
    };

    /// The key of the texture of @p path whose texels are @p content, in the resource cache; empty for an empty path
    [[nodiscard]] PoolString TextureKeyOf(PoolString path, TexelContent content);

    /**
     * @brief The picture of the sprite @p spriteId of the TextureLibrary, else of the file @p texturePath
     *
     * A set sprite id wins over the path. Without either the picture is empty and nothing is said; a sprite the library lacks or a file that
     * does not load is logged under @p owner. @p content is what the shader reads of it: a map of numbers loaded as colour would be
     * decoded as sRGB. Main thread.
     */
    [[nodiscard]] SurfacePicture LoadSurfacePicture(PoolString spriteId, PoolString texturePath, StringView owner, TexelContent content = TexelContent::Color);

}  // namespace BECore
