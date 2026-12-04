#pragma once

#include <BECore/Renderer/ITexture.h>
#include <BECore/Renderer/TextureMips.h>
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
        /// Room for the chain of any side a uint32_t holds, in place, so a draw reaches a level without the heap
        static constexpr uint32_t kMaxLevels = 32;

        SDLMipTextures() = default;
        ~SDLMipTextures();
        SDLMipTextures(SDLMipTextures&& other) noexcept;
        SDLMipTextures& operator=(SDLMipTextures&& other) noexcept;
        SDLMipTextures(const SDLMipTextures&) = delete;
        SDLMipTextures& operator=(const SDLMipTextures&) = delete;

        /// Static textures of @p backend for the levels @p mips allows of @p rgba (RGBA8, red first, straight alpha, rows from the top),
        /// each blending by alpha and counted as an upload; the error is SDL's, and then nothing is left behind or counted
        [[nodiscard]] static std::expected<SDLMipTextures, String> Upload(SDLRendererBackend& backend, const uint8_t* rgba, uint32_t width, uint32_t height, TextureMips mips);

        void Destroy();

        /// Level 0 included; 0 when there is no texture
        [[nodiscard]] uint32_t GetCount() const {
            return _count;
        }

        /// Null from GetCount() on
        [[nodiscard]] SDL_Texture* Get(uint32_t level) const {
            return level < _count ? _handles[level] : nullptr;
        }

    private:
        Array<SDL_Texture*, kMaxLevels> _handles{};
        uint32_t _count = 0;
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
