#pragma once

#include <BECore/Math/Rect.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Renderer/Gpu/IGpuDevice.h>
#include <BECore/Renderer/IRenderTarget.h>
#include <BECore/Renderer/Render3D/ScreenReflections.h>
#include <BECore/Types/Types.h>
#include <cstdint>
#include <expected>

namespace BECore {

    class IRenderer;
    class ShaderLibrary;

    /**
     * @brief What a screen-space reflection reads: the lit picture and its blurred halvings in one atlas
     *
     * One texture, because the reflection shader has no more slots. The picture is at its left at full size, and the
     * kScreenReflectionBlurLevels halvings are stacked in a column beside it (GetTile()); the shader mirrors that layout from the picture's
     * size alone (`config/shaders/ScreenReflection.slangh`). A pass cannot sample its own target, so each halving is made in a target of
     * its own and then copied into its tile. A reader stays half a texel inside a tile: the texels around it belong to other tiles.
     * Main thread, with the device of Prepare(); call Reset() before the renderer is destroyed.
     */
    class ScreenReflectionSource {
    public:
        /**
         * @brief Makes or keeps the pipelines and the targets for a picture of @p width x @p height
         *
         * The targets are made again when the size changed (the old ones are let go first). Allocates only then.
         *
         * @return why there is no source: an empty picture, a device without ColorFormat::Rgba16Float, a pipeline or a target the device
         * refuses. Nothing is recorded by it either way.
         */
        [[nodiscard]] std::expected<void, String> Prepare(IRenderer& renderer, IGpuDevice& device, uint32_t width, uint32_t height);

        /// Records the halvings of @p hdr and the atlas; valid after a successful Prepare() with the size of @p hdr
        void Record(IGpuDevice& device, IRenderTarget& hdr);

        /// The atlas; valid after a successful Prepare()
        [[nodiscard]] IRenderTarget& GetAtlas() const {
            return *_atlas;
        }

        /// Lets go of the targets (a frame without reflections), keeps the pipelines
        void Release();

        /// Makes the pipelines of shaders replaced after @p seenRevision anew, as Renderer3D does its own
        void FollowShaderReplacements(IGpuDevice& device, const ShaderLibrary& library, uint64_t seenRevision);

        /// Lets go of the targets and the pipelines
        void Reset();

        /// The size of the atlas of a picture of @p width x @p height, as a rect at the origin
        [[nodiscard]] static Rect GetAtlasRect(uint32_t width, uint32_t height);

        /// Where in the atlas level @p level lies, in texels: 0 is the picture, 1 to kScreenReflectionBlurLevels its halvings
        [[nodiscard]] static Rect GetTile(uint32_t width, uint32_t height, uint32_t level);

        /// The pipeline that writes a level into its tile: `Rgba16Float`, a full-screen triangle, no depth
        [[nodiscard]] static PipelineDesc MakeCopyPipelineDesc();

        /// The pipeline that halves a level, the same but for its shader and constants
        [[nodiscard]] static PipelineDesc MakeDownsamplePipelineDesc();

    private:
        IntrusivePtr<IGpuPipeline> _copy;
        IntrusivePtr<IGpuPipeline> _downsample;
        Array<IntrusivePtr<IRenderTarget>, kScreenReflectionBlurLevels> _levels;  ///< level i + 1 of the atlas
        IntrusivePtr<IRenderTarget> _atlas;
        uint32_t _width = 0;  ///< the picture's size the targets were made for
        uint32_t _height = 0;
    };

}  // namespace BECore
