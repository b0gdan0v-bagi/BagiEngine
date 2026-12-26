#include "SpriteRendererComponent.h"

#include <BECore/GameManager/CoreManager.h>
#include <BECore/Resource/ResourceManager.h>
#include <BECore/Resource/TextureLibrary.h>
#include <Generated/SpriteRendererComponent.gen.hpp>

namespace BECore {

    namespace {
        void ResolveFromLibrary(PoolString spriteId, PoolString& texturePath, Rect& srcRect) {
            if (spriteId.Empty()) {
                return;
            }
            const auto* entry = CoreManager::GetTextureLibrary().GetSprite(spriteId);
            if (!entry) {
                LOG_ERROR("SpriteRendererComponent: sprite '{}' not found in TextureLibrary", spriteId.ToStringView());
                return;
            }
            texturePath = entry->texturePath;
            srcRect = entry->srcRect;
        }
    }  // namespace

    void SpriteRendererComponent::OnAttached() {
        _material.Load();
        ResolveFromLibrary(_spriteId, _texturePath, _srcRect);

        if (!_texturePath.Empty()) {
            LoadTexture();
        }
    }

    void SpriteRendererComponent::OnDetached() {
        _pending.Reset();
    }

    void SpriteRendererComponent::OnPropertyWritten(StringView field) {
        // An empty name is the inspector's: any field may have changed
        if (field.empty() || field == "material") {
            _material.Load();
        }
        // Any other field is read at draw time, and a reload would drop a texture of SetTexture()
        if (field == "spriteId" || field == "texturePath") {
            ReloadTexture();
        }
    }

    void SpriteRendererComponent::CollectAssets(Vector<PoolString>& assets) const {
        assets.push_back(CoreManager::GetTextureLibrary().FindTexturePath(_spriteId, _texturePath));
        assets.push_back(_material.materialPath);
    }

    void SpriteRendererComponent::ReloadTexture() {
        _texture.Reset();
        _pending.Reset();

        ResolveFromLibrary(_spriteId, _texturePath, _srcRect);

        if (_node && !_texturePath.Empty()) {
            LoadTexture();
        }
    }

    bool SpriteRendererComponent::IsFieldSaved(StringView field) const {
        if (field != "texturePath" && field != "srcRect") {
            return true;
        }
        return _spriteId.Empty() || CoreManager::GetTextureLibrary().GetSprite(_spriteId) == nullptr;
    }

    void SpriteRendererComponent::LoadTexture() {
        _pending.Reset();
        if (_loadInBackground) {
            _texture.Reset();
            _pending = CoreManager::GetResourceManager().Request<ITexture>(_texturePath.ToStringView());
            return;
        }
        _texture = CoreManager::GetResourceManager().Load<ITexture>(_texturePath.ToStringView());
        if (!_texture) {
            LOG_ERROR("SpriteRendererComponent: failed to load texture '{}'", _texturePath.ToStringView());
        }
    }

    void SpriteRendererComponent::SetTexture(IntrusivePtr<ITexture> texture) {
        _pending.Reset();
        _texture = ResourceHandle<ITexture>(std::move(texture));
    }

    const ResourceHandle<ITexture>& SpriteRendererComponent::TakeDelivered() const {
        if (_pending.IsReady()) {
            _texture = _pending.GetHandle();
            _pending.Reset();
        } else if (_pending.IsFailed()) {
            LOG_ERROR("SpriteRendererComponent: failed to load texture '{}'", _texturePath.ToStringView());
            _pending.Reset();
        }
        return _texture;
    }

}  // namespace BECore
