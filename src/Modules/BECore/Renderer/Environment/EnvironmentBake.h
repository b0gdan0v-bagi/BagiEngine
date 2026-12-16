#pragma once

#include <BECore/Math/Vec3.h>
#include <BECore/Renderer/Environment/EnvironmentData.h>
#include <BECore/Types/Types.h>
#include <cstdint>
#include <expected>

namespace BECore {

    /// The faces of a cube map, in the order `EnvironmentSourceFromCube` takes them: +X, -X, +Y, -Y, +Z, -Z
    constexpr size_t kCubeFaceCount = 6;
    /// The least height of a source (and the least side of a cube face): below it the levels have nothing to filter
    constexpr uint32_t kBakeMinHeight = 8;
    /// The samples of the lobe filter per texel of a level
    constexpr uint32_t kBakeLobeSamples = 256;
    /// The widest image the irradiance is projected from: nine coefficients need no more
    constexpr uint32_t kBakeIrradianceWidth = 128;

    /// An environment image to bake: equirectangular (`EquirectUv()`, row 0 up), linear radiance, row by row
    struct EnvironmentSource {
        uint32_t width = 0;
        uint32_t height = 0;
        Vector<Vec3> texels;  ///< `width * height`; the bake clamps each channel to the finite half range, NaN and negative to 0
    };

    struct BakeOptions {
        uint32_t maxWidth = kEnvironmentMaxWidth;  ///< level 0 is the source reduced to at most this wide (even, 16 to `kEnvironmentMaxWidth`)
        uint32_t levels = kEnvironmentLevels;      ///< levels of the specular texture, level 0 the sky itself
    };

    /**
     * @brief An equirectangular source made of the six faces of a cube map, each a square of one size
     *
     * The faces are in the OpenGL cube map orientation (the order of `kCubeFaceCount`) with row 0 of a face at its `t` = 0: a side face is
     * upright, +Y has its top row toward -Z and -Y toward +Z. A face is read bilinearly and clamped at its own edges (no filtering across
     * a cube edge). The result is twice a face side wide, at most `kEnvironmentMaxWidth`. The error is a line for a log.
     */
    [[nodiscard]] std::expected<EnvironmentSource, String> EnvironmentSourceFromCube(Span<const EnvironmentSource, kCubeFaceCount> faces);

    /**
     * @brief The specular levels and the irradiance of an image, in the contract of `Renderer/Environment/CLAUDE.md`
     *
     * Pure CPU and deterministic (a Hammersley set, no random numbers). The levels are prefiltered by GGX importance sampling of a
     * pyramid of the image, so a bright sun leaves no fireflies; "The bake" of that file says how. The cost is `kBakeLobeSamples` pyramid
     * lookups per texel of levels 1 and up: the cook's, never a frame's. The error is a line for a log: a source whose width is not twice its
     * height or whose height is below `kBakeMinHeight`, a texel count that is not `width * height`, a `maxWidth` out of range, a level
     * count of 0 or past what the sides (or `kEnvironmentMaxLevels`) allow.
     */
    [[nodiscard]] std::expected<EnvironmentData, String> BakeEnvironment(const EnvironmentSource& source, const BakeOptions& options = {});

}  // namespace BECore
