#include "SkeletonSprites.h"

#include <BECore/GameManager/CoreManager.h>
#include <BECore/Renderer/DrawTransform.h>
#include <BECore/Resource/ResourceManager.h>
#include <BECore/Resource/TextureLibrary.h>

namespace BECore {

    namespace {

        /// Corners of `MakeQuadUvs`: top-left and bottom-right bound the rectangle
        constexpr size_t kUvTopLeft = 0;
        constexpr size_t kUvBottomRight = 3;

        void AddName(PoolString name, UnorderedPoolMap<uint32_t>& indices, Vector<PoolString>& names) {
            if (name.Empty()) {
                return;
            }
            if (indices.emplace(name, static_cast<uint32_t>(names.size())).second) {
                names.push_back(name);
            }
        }

        /// Empty when the resolver gave no texture or one without size (its uvs would divide by zero)
        SkeletonSprite MakeSprite(const SkeletonSource& source) {
            SkeletonSprite sprite;
            if (!source.texture) {
                return sprite;
            }
            const Optional<Array<Vec2, 4>> uvs = MakeQuadUvs(*source.texture, &source.source, false, false);
            if (!uvs) {
                return sprite;
            }
            sprite.texture = source.texture;
            sprite.uvMin = (*uvs)[kUvTopLeft];
            sprite.uvMax = (*uvs)[kUvBottomRight];
            return sprite;
        }

    }  // namespace

    SkeletonSource ResolveLibrarySprite(PoolString name) {
        SkeletonSource source;
        const SpriteEntry* entry = CoreManager::GetTextureLibrary().GetSprite(name);
        if (!entry || entry->texturePath.Empty()) {
            return source;
        }
        source.texture = CoreManager::GetResourceManager().Load<ITexture>(entry->texturePath.ToStringView());
        source.source = entry->srcRect;
        return source;
    }

    SkeletonSpriteSet::SkeletonSpriteSet(const SkeletonData& data) {
        for (const SkeletonSkin& skin : data.skins) {
            for (const SkeletonSkinEntry& entry : skin.entries) {
                AddName(entry.attachment.sprite, _indices, _names);
            }
        }
        _sprites.resize(_names.size());
    }

    void SkeletonSpriteSet::Bind(SkeletonSpriteResolver resolver) {
        _resolved = 0;
        for (size_t i = 0; i < _names.size(); ++i) {
            _sprites[i] = MakeSprite(resolver(_names[i]));
            if (_sprites[i].texture) {
                ++_resolved;
            } else {
                LOG_WARNING("SkeletonSpriteSet: sprite '{}' did not resolve, its attachments draw nothing", _names[i].ToStringView());
            }
        }
        ++_bindCount;
    }

    void SkeletonSpriteSet::Release() {
        for (SkeletonSprite& sprite : _sprites) {
            sprite.texture.Reset();
        }
        _resolved = 0;
        ++_bindCount;
    }

    uint32_t SkeletonSpriteSet::FindSprite(PoolString name) const {
        const auto found = _indices.Find(name);
        if (found == _indices.end() || !_sprites[found->second].texture) {
            return kNoSprite;
        }
        return found->second;
    }

}  // namespace BECore
