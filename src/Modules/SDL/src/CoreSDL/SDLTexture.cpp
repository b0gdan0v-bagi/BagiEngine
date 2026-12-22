#include "SDLTexture.h"

#include <CoreSDL/SDLRendererBackend.h>
#include <CoreSDL/SDLUtils.h>
#include <Generated/SDLTexture.gen.hpp>
#include <SDL3/SDL.h>

namespace BECore {

    SDLMipTextures::~SDLMipTextures() {
        Destroy();
    }

    SDLMipTextures::SDLMipTextures(SDLMipTextures&& other) noexcept : _handles(std::exchange(other._handles, {})), _count(std::exchange(other._count, 0)), _applied(other._applied) {}

    SDLMipTextures& SDLMipTextures::operator=(SDLMipTextures&& other) noexcept {
        if (this != &other) {
            Destroy();
            _handles = std::exchange(other._handles, {});
            _count = std::exchange(other._count, 0);
            _applied = other._applied;
        }
        return *this;
    }

    std::expected<SDLMipTextures, String> SDLMipTextures::Upload(SDLRendererBackend& backend, const uint8_t* rgba, const MipChain& chain) {
        SDLMipTextures textures;
        for (uint32_t level = 0; level < chain.GetLevelCount(); ++level) {
            const int levelWidth = static_cast<int>(chain.GetWidth(level));
            const int levelHeight = static_cast<int>(chain.GetHeight(level));
            // RGBA32 is the byte order R,G,B,A on any endianness, which is what the caller hands over
            SDL_Texture* handle = SDL_CreateTexture(backend.GetSDLRenderer(), SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC, levelWidth, levelHeight);
            if (!handle) {
                return std::unexpected(Format("cannot create a {}x{} texture: {}", levelWidth, levelHeight, SDL_GetError()));
            }
            textures._handles[textures._count++] = handle;
            const uint8_t* pixels = level == 0 ? rgba : chain.GetLevel(level).data();
            if (!SDL_UpdateTexture(handle, nullptr, pixels, levelWidth * static_cast<int>(MipChain::kTexelBytes))) {
                return std::unexpected(Format("cannot fill a {}x{} texture: {}", levelWidth, levelHeight, SDL_GetError()));
            }
            SDL_SetTextureBlendMode(handle, SDL_BLENDMODE_BLEND);
        }
        for (uint32_t level = 0; level < textures._count; ++level) {
            backend.CountTextureUpload(chain.GetWidth(level), chain.GetHeight(level));
        }
        return textures;
    }

    void SDLMipTextures::ApplyState(uint32_t level, BlendMode blend, const Color& tint) const {
        SDL_Texture* handle = Get(level);
        ASSERT(handle);
        AppliedState& applied = _applied[level];
        if (applied.blend != blend) {
            SDL_SetTextureBlendMode(handle, SDLUtils::ToSDLBlendMode(blend));
            applied.blend = blend;
        }
        if (applied.tint.r != tint.r || applied.tint.g != tint.g || applied.tint.b != tint.b) {
            SDL_SetTextureColorMod(handle, tint.r, tint.g, tint.b);
            applied.tint.r = tint.r;
            applied.tint.g = tint.g;
            applied.tint.b = tint.b;
        }
        if (applied.tint.a != tint.a) {
            SDL_SetTextureAlphaMod(handle, tint.a);
            applied.tint.a = tint.a;
        }
    }

    void SDLMipTextures::ApplyBlend(uint32_t level, BlendMode blend) const {
        SDL_Texture* handle = Get(level);
        ASSERT(handle);
        AppliedState& applied = _applied[level];
        if (applied.blend != blend) {
            SDL_SetTextureBlendMode(handle, SDLUtils::ToSDLBlendMode(blend));
            applied.blend = blend;
        }
    }

    void SDLMipTextures::Destroy() {
        for (uint32_t level = 0; level < _count; ++level) {
            SDL_DestroyTexture(_handles[level]);
        }
        _handles = {};
        _count = 0;
    }

    ResourceState SDLTexture::GetState() const {
        return _state;
    }

    PoolString SDLTexture::GetPath() const {
        return _path;
    }

    uint64_t SDLTexture::GetMemoryUsage() const {
        return MipChain::ChainBytes(static_cast<uint32_t>(_width), static_cast<uint32_t>(_height), _levels.GetCount());
    }

    PoolString SDLTexture::GetTypeName() const {
        return "SDLTexture"_intern;
    }

    float SDLTexture::GetWidth() const {
        return _width;
    }

    float SDLTexture::GetHeight() const {
        return _height;
    }

    uint32_t SDLTexture::GetMipLevelCount() const {
        return std::max(_levels.GetCount(), 1u);
    }

    bool SDLTexture::TakeContent(ITexture& fresh) {
        auto* other = dynamic_cast<SDLTexture*>(&fresh);
        if (!other || other->_state != ResourceState::Loaded) {
            return false;
        }
        // The levels carry the record of what SDL was last told about each of them, so the record stays with its texture
        std::swap(_levels, other->_levels);
        std::swap(_width, other->_width);
        std::swap(_height, other->_height);
        std::swap(_state, other->_state);
        return true;
    }

    void SDLTexture::SetLoaded(PoolString path, SDLMipTextures levels, float width, float height) {
        _path = path;
        _levels = std::move(levels);
        _width = width;
        _height = height;
        _state = ResourceState::Loaded;
    }

    void SDLTexture::SetFailed(PoolString path) {
        _path = path;
        _state = ResourceState::Failed;
    }

}  // namespace BECore
