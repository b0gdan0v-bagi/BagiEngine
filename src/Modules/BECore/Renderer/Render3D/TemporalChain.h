#pragma once

#include <BECore/Math/Mat4.h>
#include <BECore/Math/Vec2.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Renderer/Gpu/IGpuDevice.h>
#include <BECore/Renderer/IRenderTarget.h>
#include <BECore/Renderer/Render3D/MotionVectors.h>
#include <BECore/Renderer/Render3D/PostSettings.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <cstdint>
#include <expected>

namespace BECore {

    class IRenderer;
    class ShaderLibrary;
    struct SceneDepth;

    /// The passes of the temporal anti-aliasing, each a pipeline of its own
    CORE_ENUM(TemporalPass, uint8_t,
              Resolve,  ///< the HDR target, the history, the motion and both depths into the history of this picture
              Sharpen)  ///< that history, sharpened, into the HDR target

    /// What the temporal anti-aliasing reads of a picture besides its colour, its depth and its motion
    struct TemporalInput {
        IGpuDepthTexture* previousDepth = nullptr;  ///< the lit pass's depth of the previous moment; read only when there is a history
        Mat4 previousFromView;                      ///< PreviousFromView() of the two cameras
        float previousNearPlane = 0.0f;             ///< of the camera that wrote `previousDepth`
        float previousFarPlane = 0.0f;
    };

    /**
     * @brief The temporal anti-aliasing of the post chain: blends each picture, drawn through a camera jittered by JitterOfKey(), with the
     * history of the pictures before it, ahead of every other step
     *
     * Knows no scene; PostChain owns it. It keeps two `Rgba16Float` histories of the picture's size: the one of the previous moment, which is
     * read, and the one of this moment, which is written, so a moment drawn again reads and writes the same. Advance() says which picture is
     * drawn and Record() draws it; the caller keeps the depth of the previous moment and swaps it when Advance() says so. Main thread, with the
     * device of Prepare(); call Reset() before the renderer is destroyed.
     */
    class TemporalChain {
    public:
        /**
         * @brief Makes or keeps the pipelines and the histories for a picture of @p width x @p height
         *
         * The histories are made again when the size changed, and hold nothing then. Allocates only then.
         *
         * @return why the chain cannot run: a pipeline or a target the device refuses. Nothing is recorded by it either way.
         */
        [[nodiscard]] std::expected<void, String> Prepare(IRenderer& renderer, IGpuDevice& device, uint32_t width, uint32_t height, const TemporalAaSettings& settings);

        /**
         * @brief Takes the picture that Record() draws next: the @p step it is from the last one, the @p jitter it is drawn with (a share of the
         * picture, u right and v down) and whether the camera or something in it @p changed since the previous moment
         *
         * @return whether the last picture is the previous moment now, so that the depth it was drawn with is the previous one
         */
        bool Advance(TemporalStep step, const Vec2& jitter, bool changed);

        /// Records the blend of @p hdr, the target the lit pass drew into at the size of the last Prepare(), with the history, and writes the
        /// result back into it. @p depth is that pass's, @p motion the MotionPass target of this picture. After Advance()
        void Record(IGpuDevice& device, IRenderTarget& hdr, const SceneDepth& depth, IRenderTarget& motion, const TemporalInput& input);

        /// Whether more moments would still change the picture: less than a jitter cycle of them has passed since the last change
        [[nodiscard]] bool NeedsFrames() const {
            return _written && _settled < kJitterLength;
        }

        /// Forgets the history: the next picture stands alone
        void Drop() {
            _written = false;
            _hasHistory = false;
        }

        /// Lets go of the histories, keeps the pipelines
        void Release();

        /// Makes the pipelines of shaders replaced after @p seenRevision anew, as Renderer3D does its own
        void FollowShaderReplacements(IGpuDevice& device, const ShaderLibrary& library, uint64_t seenRevision);

        /// Lets go of the histories and the pipelines
        void Reset();

        /// The description of the pipeline of @p pass: `Rgba16Float`, a full-screen triangle, no depth
        [[nodiscard]] static PipelineDesc MakePipelineDesc(TemporalPass pass);

    private:
        static constexpr size_t kPassCount = EnumUtils<TemporalPass>::Count();

        Array<IntrusivePtr<IGpuPipeline>, kPassCount> _pipelines;  ///< by TemporalPass
        Array<IntrusivePtr<IRenderTarget>, 2> _histories;
        uint32_t _width = 0;  ///< of the histories
        uint32_t _height = 0;
        uint32_t _current = 0;  ///< the history of the moment drawn; the other one is that of the previous moment
        uint32_t _age = 0;      ///< the moments blended into the previous history
        uint32_t _settled = 0;  ///< the moments since the last change
        float _sharpness = 0.0f;
        Vec2 _jitter;  ///< of the last Advance()
        Vec2 _previousJitter;
        bool _written = false;     ///< the history of _current holds the last picture
        bool _hasHistory = false;  ///< the other one holds the previous moment
    };

}  // namespace BECore
