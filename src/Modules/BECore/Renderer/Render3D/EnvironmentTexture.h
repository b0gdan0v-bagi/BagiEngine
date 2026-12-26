#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/Renderer/Render3D/Environment3D.h>
#include <BECore/Types/Types.h>
#include <expected>

namespace BECore {

    class IRenderer;

    /// The largest cooked environment file the loader reads: far above a sky of `kEnvironmentMaxWidth` with its levels, which is a few megabytes
    constexpr size_t kMaxEnvironmentFileBytes = size_t{16} * 1024 * 1024;

    /**
     * @brief Reads the cooked file of the environment image at the virtual path @p sourcePath (`CookedEnvironmentPath()`) and makes its texture on @p renderer
     *
     * The path names the source, a `.hdr` or a `.skybox.xml`; the source itself is never read here (`Renderer/Environment/CLAUDE.md`). The result
     * holds the specular texture, the irradiance and the level count; the intensity, the yaw and the sky switches stay at their defaults, they are
     * the caller's. The texture belongs to @p renderer and is lost with its device.
     *
     * @return why there is no environment: the error names @p sourcePath and says whether the cooked file is missing (then it names the file and the
     * cook that makes it), cannot be read, is refused by the reader (its line follows) or the renderer made no texture of it
     */
    [[nodiscard]] std::expected<Environment3D, String> LoadEnvironmentTexture(IRenderer& renderer, PoolString sourcePath);

    /**
     * @brief LoadEnvironmentTexture() of two skies to blend between: the cooked files of both, read into one pair texture (`MakeEnvironmentPair()`)
     *
     * The result has the pair as its texture, the irradiance of @p firstPath and a `blend` with that of @p secondPath at weight 0, which is the
     * caller's to set.
     *
     * @return why there is no environment: a file fails as for LoadEnvironmentTexture(), the two cannot be paired (both paths are named) or the
     * renderer made no texture of the pair
     */
    [[nodiscard]] std::expected<Environment3D, String> LoadEnvironmentPairTexture(IRenderer& renderer, PoolString firstPath, PoolString secondPath);

}  // namespace BECore
