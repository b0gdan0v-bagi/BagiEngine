#pragma once

#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Renderer/Gpu/IGpuDevice.h>
#include <BECore/Renderer/IRenderTarget.h>
#include <BECore/Renderer/Render3D/PostSettings.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <cstdint>
#include <expected>

namespace BECore {

    class IRenderer;
    class ShaderLibrary;
    struct SceneDepth;

    /// The passes of the motion blur, each a pipeline of its own
    CORE_ENUM(MotionBlurStep, uint8_t,
              TileX,      ///< the motion of the picture to the longest half streak, in pixels, of each run of a tile's width
              TileY,      ///< the same over each run of a tile's height: one texel per tile
              Neighbors,  ///< the longest of the 3 x 3 tiles around each
              Gather)     ///< full size: the picture blurred along those streaks, into a target of its own

    /**
     * @brief The motion blur of the post chain: smears what moved on screen along its way, into a target the bloom and the tonemap read in the
     * HDR target's place
     *
     * Knows no scene; PostChain owns it. It makes four `Rgba16Float` targets, the three of tiles (MotionBlurShutter::tileSize) and one of the
     * picture's size, and records the four passes of MotionBlurStep, which change nothing they read. A pixel that nothing moving reaches is
     * written as the texel it was read from. Main thread, with the device of Prepare(); call Reset() before the renderer is destroyed.
     */
    class MotionBlurChain {
    public:
        /**
         * @brief Makes or keeps the pipelines and the targets for a picture of @p width x @p height and @p settings
         *
         * The targets are made again when the size or the side of a tile changed (the old ones are let go first). Allocates only then.
         *
         * @return why the chain cannot run: settings that are off (IsMotionBlurOn()), a picture without a size, a device without
         * ColorFormat::Rgba16Float, a pipeline or a target the device refuses. Nothing is recorded by it either way.
         */
        [[nodiscard]] std::expected<void, String> Prepare(IRenderer& renderer, IGpuDevice& device, uint32_t width, uint32_t height, const MotionBlurSettings& settings);

        /**
         * @brief Records the passes that blur @p hdr by @p motion (the MotionPass target of this picture) and @p depth, both of the size of
         * the last Prepare(), as @p hdr is; valid after a successful Prepare()
         *
         * @p interval is the seconds between the moment drawn and the previous one, as MakeMotionBlurShutter() takes it.
         *
         * @return the blurred picture, of the size of @p hdr
         */
        IRenderTarget& Record(IGpuDevice& device, IRenderTarget& hdr, const SceneDepth& depth, IRenderTarget& motion, float interval);

        /// Lets go of the targets, keeps the pipelines
        void Release();

        /// Makes the pipelines of shaders replaced after @p seenRevision anew, as Renderer3D does its own
        void FollowShaderReplacements(IGpuDevice& device, const ShaderLibrary& library, uint64_t seenRevision);

        /// Lets go of the targets and the pipelines
        void Reset();

        /// The description of the pipeline of @p step: `Rgba16Float`, a full-screen triangle, no depth
        [[nodiscard]] static PipelineDesc MakePipelineDesc(MotionBlurStep step);

    private:
        static constexpr size_t kStepCount = EnumUtils<MotionBlurStep>::Count();

        Array<IntrusivePtr<IGpuPipeline>, kStepCount> _pipelines;  ///< by MotionBlurStep
        IntrusivePtr<IRenderTarget> _columns;                      ///< of TileX: tiles across, the picture's rows
        IntrusivePtr<IRenderTarget> _tiles;
        IntrusivePtr<IRenderTarget> _neighbors;
        IntrusivePtr<IRenderTarget> _blurred;
        uint32_t _width = 0;  ///< the picture's size the targets were made for (scaled under Scene3D::renderScale)
        uint32_t _height = 0;
        uint32_t _tileSize = 0;        ///< and the side of a tile
        MotionBlurSettings _settings;  ///< of the last Prepare()
    };

}  // namespace BECore
