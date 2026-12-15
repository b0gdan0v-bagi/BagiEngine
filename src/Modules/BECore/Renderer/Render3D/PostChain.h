#pragma once

#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Renderer/Gpu/IGpuDevice.h>
#include <BECore/Renderer/IRenderTarget.h>
#include <BECore/Renderer/Render3D/PostSettings.h>
#include <BECore/Types/Types.h>
#include <cstdint>
#include <expected>

namespace BECore {

    class IRenderer;
    class ShaderLibrary;

    /**
     * @brief The passes that follow the 3D picture once it is drawn into a float target: today the tonemap, which writes the output.
     *
     * Knows no scene: Renderer3D draws its lit pass into ColorTarget() and then calls Resolve(). Owns the target (the output's size, made again
     * when that changes) and one pipeline per operator it has been asked for. Main thread, with the device of Prepare(); call Reset() before
     * the renderer is destroyed.
     */
    class PostChain {
    public:
        /**
         * @brief Makes or keeps the HDR target of the output's size and the pipeline of @p settings.tonemap
         *
         * @return why the chain cannot run: a device without ColorFormat::Rgba16Float, no tonemap or an exposure not above 0 in @p settings, no
         * size, a target or a pipeline the device refuses. Nothing is recorded by it either way.
         */
        [[nodiscard]] std::expected<void, String> Prepare(IRenderer& renderer, IGpuDevice& device, uint32_t width, uint32_t height, const PostSettings& settings);

        /// The target the lit pass draws into; valid after a successful Prepare()
        [[nodiscard]] IRenderTarget& ColorTarget() const {
            return *_target;
        }

        /**
         * @brief Records the pass that draws the tonemapped picture over the whole output
         *
         * @p outputPass says where (`target`, the caller's `colorLoadOp` and `depth` are not read: the pass clears, since a triangle that covers
         * the target replaces it, and has no depth). After the pass of ColorTarget(), and valid after a successful Prepare().
         */
        void Resolve(IGpuDevice& device, const PassDesc& outputPass);

        /// Makes the pipelines of shaders replaced after @p seenRevision anew, as Renderer3D does its own
        void FollowShaderReplacements(IGpuDevice& device, const ShaderLibrary& library, uint64_t seenRevision);

        /// Lets go of the target and the pipelines
        void Reset();

        /// The description of the pipeline that draws the tonemap @p tonemap (not None): the output's format, no depth, a full-screen triangle
        [[nodiscard]] static PipelineDesc MakeTonemapPipelineDesc(Tonemap tonemap);

    private:
        static constexpr size_t kOperatorCount = 2;  ///< Aces and Agx

        IntrusivePtr<IRenderTarget> _target;
        Array<IntrusivePtr<IGpuPipeline>, kOperatorCount> _pipelines;  ///< by operator, the one after None first
        Tonemap _tonemap = Tonemap::None;
        float _exposure = 1.0f;
    };

}  // namespace BECore
