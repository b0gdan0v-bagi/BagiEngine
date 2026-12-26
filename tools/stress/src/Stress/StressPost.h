#pragma once

#include <BECore/Renderer/Render3D/AmbientOcclusion.h>
#include <BECore/Renderer/Render3D/PostSettings.h>
#include <BECore/Renderer/Render3D/ScreenReflections.h>
#include <BECore/Types/Types.h>
#include <Stress/StressSettings.h>
#include <cstdint>

namespace BECore::Stress {

    /// The side of the colour table of `--stress-post=lut`: N x N x N colours as a strip of N slices (`IsLutStrip()`)
    inline constexpr uint32_t kStressLutSize = 16;

    /**
     * @brief The settings of the steps @p post asks for; the other steps stay at their defaults, which are off.
     *
     * The values are fixed: every step touches every pixel, so what it costs does not depend on them. The depth of field is the exception (a pixel in
     * focus gathers nothing), so its lens leaves most of the picture blurred. `ldr.grade.lut` is left empty, since a texture belongs to a renderer;
     * `post.lut` only decides whether the table is made and given to it.
     */
    [[nodiscard]] PostSettings MakePostSettings(const StressPost& post);

    /// The screen-space reflections `ssr` asks for, off without the step. A field of its own in a scene and on a camera, not one of PostSettings
    [[nodiscard]] ScreenReflectionSettings MakeScreenReflectionSettings(const StressPost& post);

    /**
     * @brief The ambient occlusion `--stress-ao` asks for, off without a quality.
     *
     * Strength and radius are fixed, so that two runs differ by the quality alone.
     */
    [[nodiscard]] AmbientOcclusionSettings MakeAmbientOcclusionSettings(Optional<AmbientOcclusionQuality> quality);

    /// The RGBA bytes of a mild grade as a strip of kStressLutSize slices (the layout of `Scene/Spatial/CLAUDE.md`): a soft S curve on every channel
    [[nodiscard]] Vector<uint8_t> MakeLutPixels();

}  // namespace BECore::Stress
