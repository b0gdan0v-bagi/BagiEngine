#pragma once

#include <BECore/Math/Color.h>
#include <BECore/Renderer/BlendMode.h>
#include <BECore/Renderer/ITexture.h>
#include <BECore/Renderer/MipChain.h>
#include <BECore/Types/Types.h>
#include <cstdint>
#include <expected>

struct SDL_Texture;

namespace BECore {

    class SDLRendererBackend;
    class SDLTextureLoader;

    /**
     * @brief The SDL textures of one picture: level 0 and each further level of its mip chain as a texture of its own, because SDL_Renderer
     * has no mipmaps. It owns them, and they are made and destroyed together, on the main thread like every GPU call.
     */
    class SDLMipTextures {
    public:
        [[deprecated("use MipChain::kMaxLevels")]] static constexpr uint32_t kMaxLevels = MipChain::kMaxLevels;

        SDLMipTextures() = default;
        ~SDLMipTextures();
        SDLMipTextures(SDLMipTextures&& other) noexcept;
        SDLMipTextures& operator=(SDLMipTextures&& other) noexcept;
        SDLMipTextures(const SDLMipTextures&) = delete;
        SDLMipTextures& operator=(const SDLMipTextures&) = delete;

        /// Static textures of @p backend for level 0 in @p rgba (RGBA8, red first, straight alpha, rows from the top) and the further levels
        /// of @p chain, which was built from it; each blends by alpha and is counted as an upload. The error is SDL's, and then nothing is
        /// left behind or counted
        [[nodiscard]] static std::expected<SDLMipTextures, String> Upload(SDLRendererBackend& backend, const uint8_t* rgba, const MipChain& chain);

        void Destroy();

        /// Level 0 included; 0 when there is no texture
        [[nodiscard]] uint32_t GetCount() const {
            return _count;
        }

        /// Null from GetCount() on
        [[nodiscard]] SDL_Texture* Get(uint32_t level) const {
            return level < _count ? _handles[level] : nullptr;
        }

        /// Gives level @p level the blend mode and the color and alpha modulation of a draw, setting only what differs from what it was
        /// last given: each SDL setter is a locked lookup of the texture in SDL's table of objects, and a run of sprites of one picture
        /// asks for the same state again and again. Every set of these on a level goes through here, so the record is what SDL holds.
        void ApplyState(uint32_t level, BlendMode blend, const Color& tint) const;

        /// The blend mode alone, as a geometry draw does (its colors come from the vertices)
        void ApplyBlend(uint32_t level, BlendMode blend) const;

    private:
        static constexpr uint8_t kOpaqueChannel = 255;

        struct AppliedState {
            BlendMode blend = BlendMode::Alpha;
            Color tint{kOpaqueChannel, kOpaqueChannel, kOpaqueChannel, kOpaqueChannel};
        };

        // In place, so a draw reaches a level without the heap
        Array<SDL_Texture*, MipChain::kMaxLevels> _handles{};
        uint32_t _count = 0;
        mutable Array<AppliedState, MipChain::kMaxLevels> _applied{};  // a new texture is blended by alpha and not modulated
    };

    class SDLTexture : public ITexture {
        BE_CLASS(SDLTexture)
    public:
        SDLTexture() = default;
        ~SDLTexture() override = default;

        ResourceState GetState() const override;
        PoolString GetPath() const override;
        uint64_t GetMemoryUsage() const override;
        PoolString GetTypeName() const override;

        float GetWidth() const override;
        float GetHeight() const override;
        uint32_t GetMipLevelCount() const override;

        void* GetNativeHandle() const override {
            return static_cast<void*>(GetSDLTexture());
        }

        bool TakeContent(ITexture& fresh) override;

        /// Level 0, the picture at its own size
        SDL_Texture* GetSDLTexture() const {
            return _levels.Get(0);
        }

        /// The texture of level @p level of the mip chain; null from GetMipLevelCount() on and for a texture that has none
        [[nodiscard]] SDL_Texture* GetLevelTexture(uint32_t level) const {
            return _levels.Get(level);
        }

    private:
        friend class SDLTextureLoader;
        friend class SDLRendererBackend;

        void SetLoaded(PoolString path, SDLMipTextures levels, float width, float height);
        void SetFailed(PoolString path);

        SDLMipTextures _levels;
        PoolString _path;
        ResourceState _state = ResourceState::Unloaded;
        float _width = 0.0f;
        float _height = 0.0f;
    };

}  // namespace BECore
