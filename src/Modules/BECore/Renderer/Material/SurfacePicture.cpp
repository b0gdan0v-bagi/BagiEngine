#include "SurfacePicture.h"

#include <BECore/GameManager/CoreManager.h>
#include <BECore/Resource/ResourceManager.h>
#include <BECore/Resource/TextureLibrary.h>

namespace BECore {

    namespace {

        /// @p source, in texels of @p texture, as a part of it in UV units; the whole texture for an empty rect
        Rect UvRectOf(const Rect& source, const ITexture& texture) {
            const float width = texture.GetWidth();
            const float height = texture.GetHeight();
            if (source.w <= 0.0f || source.h <= 0.0f || width <= 0.0f || height <= 0.0f) {
                return {0.0f, 0.0f, 1.0f, 1.0f};
            }
            return {source.x / width, source.y / height, source.w / width, source.h / height};
        }

    }  // namespace

    SurfacePicture LoadSurfacePicture(PoolString spriteId, PoolString texturePath, StringView owner) {
        PoolString path = texturePath;
        Rect source{};
        if (!spriteId.Empty()) {
            if (const SpriteEntry* const sprite = CoreManager::GetTextureLibrary().GetSprite(spriteId)) {
                path = sprite->texturePath;
                source = sprite->srcRect;
            } else {
                LOG_ERROR("{}: sprite '{}' not found in TextureLibrary", owner, spriteId.ToStringView());
            }
        }
        SurfacePicture picture;
        if (path.Empty()) {
            return picture;
        }
        picture.texture = CoreManager::GetResourceManager().Load<ITexture>(path.ToStringView());
        if (!picture.texture) {
            LOG_ERROR("{}: failed to load texture '{}'", owner, path.ToStringView());
            return picture;
        }
        picture.uvRect = UvRectOf(source, *picture.texture);
        return picture;
    }

}  // namespace BECore
