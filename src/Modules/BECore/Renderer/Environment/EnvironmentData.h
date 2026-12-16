#pragma once

#include <BECore/Math/Vec3.h>
#include <BECore/Renderer/HdrImage.h>
#include <BECore/Renderer/Render3D/EnvironmentShading.h>
#include <BECore/Types/Types.h>
#include <cstdint>
#include <expected>

namespace BECore {

    /// The widest level 0 of a cooked environment: a sky of 1024 x 512 half floats with its levels is about 5.5 MB
    constexpr uint32_t kEnvironmentMaxWidth = 1024;
    /// The levels the cook makes by default: widths 1024, 512, ... 32 for the maximum width
    constexpr uint32_t kEnvironmentLevels = 6;
    /// The most levels a file may name (more than any `kEnvironmentMaxWidth` has)
    constexpr uint32_t kEnvironmentMaxLevels = 12;

    /**
     * @brief What the cook makes of an environment image: the levels of the specular texture and the irradiance, in the units of the contract
     * of `Renderer/Environment/CLAUDE.md`
     *
     * Level `k` of `texels` is the radiance a GGX lobe of roughness `k / (levelCount - 1)` sees; `irradiance` is the nine coefficients of
     * `EnvironmentIrradiance()`.
     */
    struct EnvironmentData {
        uint32_t width = 0;   ///< of level 0; twice `height`
        uint32_t height = 0;  ///< of level 0
        uint32_t levelCount = 0;
        Array<Vec3, kShCoefficients> irradiance{};
        Vector<uint16_t> texels;  ///< RGBA half floats of an `HdrImage`, linear, level 0 first

        /// Whether the data can be a texture: width twice the height and at most `kEnvironmentMaxWidth`, a level count the sides allow,
        /// the texels of the chain and finite coefficients. The error is a line for a log
        [[nodiscard]] std::expected<void, String> Validate() const;

        /// The texels as the image `IRenderer::CreateHdrTexture()` takes; it views `texels`
        [[nodiscard]] HdrImage AsHdrImage() const {
            return {width, height, levelCount, {texels.data(), texels.size()}};
        }
    };

}  // namespace BECore
