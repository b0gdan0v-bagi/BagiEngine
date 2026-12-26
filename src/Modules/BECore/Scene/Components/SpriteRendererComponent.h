#pragma once

#include <BECore/Memory/Pooled.h>
#include <BECore/Renderer/BlendMode.h>
#include <BECore/Renderer/ITexture.h>
#include <BECore/Renderer/Material/SpriteMaterial.h>
#include <BECore/Resource/ResourceHandle.h>
#include <BECore/Resource/ResourceRequest.h>
#include <BECore/Scene/Components/SpriteFit.h>
#include <BECore/Scene/IComponent.h>

namespace BECore {

    class SpriteRendererComponent : public IComponent {
        BE_CLASS(SpriteRendererComponent, ICON = image, CATEGORY = render)
    public:
        BE_POOLED_SINGLE_THREAD(SpriteRendererComponent)

        SpriteRendererComponent() = default;
        ~SpriteRendererComponent() override = default;
        bool HasOnDraw() const override {
            return false;
        }

        BE_REFLECT_FIELD BE_FIELD_ATTRS(drawer(sprite)) PoolString _spriteId;
        BE_REFLECT_FIELD BE_FIELD_ATTRS(asset(Texture)) PoolString _texturePath;
        BE_REFLECT_FIELD Rect _srcRect{};
        BE_REFLECT_FIELD SpriteFit _fit = SpriteFit::Stretch;
        BE_REFLECT_FIELD BlendMode _blend = BlendMode::Alpha;  ///< how the sprite blends with what is behind it; Alpha is straight alpha
        BE_REFLECT_FIELD bool _flipX = false;                  ///< mirrors the picture left to right about its own center
        BE_REFLECT_FIELD bool _flipY = false;                  ///< mirrors the picture top to bottom
        BE_REFLECT_FIELD SpriteMaterial _material;             ///< loaded at the attach and on OnPropertyWritten(), its numbers read at every draw
        /// The texture is asked of ResourceManager::Request at the attach and on a new path, and a placeholder is drawn until it is there
        BE_REFLECT_FIELD bool _loadInBackground = false;

        void OnAttached() override;
        void OnDetached() override;
        void OnPropertyWritten(StringView field) override;
        bool WantsInspectorWrites() const override {
            return true;
        }
        /// Of a sprite id the library knows it gives the path and the rect at every attach: a copy in a file would have no effect and go stale. Of an id it lacks
        /// the fields are all there is, and are kept
        bool IsFieldSaved(StringView field) const override;
        void CollectAssets(Vector<PoolString>& assets) const override;

        /**
         * @brief Reload the texture from the sprite id or _texturePath
         *
         * Call this when _spriteId or _texturePath is changed in the editor.
         */
        BE_CPP_ONLY("engine: the editor, hot reload and ItemFaceComponent") void ReloadTexture();

        /**
         * @brief Draw a texture that does not come from the library or a path
         *
         * For a texture made from pixels (IRenderer::CreateTexture()). It is not serialized: ReloadTexture() drops it.
         * _srcRect still picks the part to draw; empty means the whole texture.
         */
        BE_CPP_ONLY("a call carries no ITexture") void SetTexture(IntrusivePtr<ITexture> texture);

        /// The texture handle (empty when the sprite has none or it is still on the way), read by SceneDrawSystem at draw time. Takes over what a
        /// background load has delivered
        BE_CPP_ONLY("a call carries no ResourceHandle") const ResourceHandle<ITexture>& GetTexture() const {
            // Asked for every sprite of every frame; almost none has a load on the way
            return _pending.HasRequest() ? TakeDelivered() : _texture;
        }

        /// Whether a background load of the texture is pending: the sprite draws its placeholder then
        BE_CPP_ONLY("engine: SceneDrawSystem draws the placeholder") [[nodiscard]] bool IsTextureLoading() const {
            return _pending.IsLoading();
        }

    private:
        /// Loads or requests _texturePath, which is not empty
        void LoadTexture();
        /// GetTexture() while a request is held: takes over a delivered texture, or drops a failed request with one log line
        const ResourceHandle<ITexture>& TakeDelivered() const;

        mutable ResourceHandle<ITexture> _texture;
        mutable AsyncHandle<ITexture> _pending;  // until GetTexture() takes its result over
    };

}  // namespace BECore
