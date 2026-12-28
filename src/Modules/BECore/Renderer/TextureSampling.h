#pragma once

#include <BECore/Utils/EnumUtils.h>
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <initializer_list>

namespace BECore {

    /// What a texture shows past UV 0 to 1: the texels of its edge, itself again, or itself turned over every other time
    CORE_ENUM(TextureWrap, uint8_t, Clamp, Repeat, Mirror)

    /// The wrap mode of each axis of a texture
    struct TextureWrapping {
        TextureWrap u = TextureWrap::Clamp;
        TextureWrap v = TextureWrap::Clamp;

        [[nodiscard]] bool operator==(const TextureWrapping&) const = default;
    };

    /// The wrap modes of each map of a surface (Material)
    struct SurfaceWraps {
        TextureWrapping baseColor;
        TextureWrapping normal;
        TextureWrapping metallicRoughness;
        TextureWrapping occlusion;
        TextureWrapping emissive;

        [[nodiscard]] bool operator==(const SurfaceWraps&) const = default;
    };

    /// The highest anisotropy level any backend samples at
    inline constexpr uint32_t kMaxTextureAnisotropy = 16;

    /// How one binding of a texture is read. It belongs to the binding, not to the texture
    struct TextureSampling {
        TextureWrapping wrap;
        uint32_t anisotropy = 1;  ///< the most samples along the squeezed axis; 1 is off

        [[nodiscard]] bool operator==(const TextureSampling&) const = default;
    };

    /// The level a device whose limit is @p limit samples at when @p level is asked for: a 0 of either counts as 1, and the result is never
    /// past kMaxTextureAnisotropy
    [[nodiscard]] constexpr uint32_t ClampAnisotropy(uint32_t level, uint32_t limit) {
        return std::clamp<uint32_t>(std::min(level, limit), 1, kMaxTextureAnisotropy);
    }

    /// The wrap modes of an axis
    inline constexpr size_t kTextureWrapCount = EnumUtils<TextureWrap>::Count();

    /// The modes of @p wraps as one number, for an order that brings equal lists together
    [[nodiscard]] inline uint32_t PackedWraps(std::initializer_list<TextureWrapping> wraps) {
        uint32_t packed = 0;
        for (const TextureWrapping& wrapping : wraps) {
            packed = static_cast<uint32_t>((packed * kTextureWrapCount + static_cast<size_t>(wrapping.u)) * kTextureWrapCount + static_cast<size_t>(wrapping.v));
        }
        return packed;
    }

    /// How many different samplings there are with a level of 1 to kMaxTextureAnisotropy: the size of a backend's cache of samplers
    inline constexpr size_t kTextureSamplingCount = kTextureWrapCount * kTextureWrapCount * kMaxTextureAnisotropy;

    /// The place of @p sampling among them, the default one first. Its level is 1 to kMaxTextureAnisotropy (ClampAnisotropy())
    [[nodiscard]] constexpr size_t TextureSamplingIndex(const TextureSampling& sampling) {
        const size_t level = sampling.anisotropy - 1;
        return (level * kTextureWrapCount + static_cast<size_t>(sampling.wrap.u)) * kTextureWrapCount + static_cast<size_t>(sampling.wrap.v);
    }

}  // namespace BECore
