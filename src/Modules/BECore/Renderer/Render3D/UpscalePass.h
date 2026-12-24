#pragma once

#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Renderer/Gpu/IGpuDevice.h>
#include <BECore/Renderer/IRenderTarget.h>
#include <BECore/Types/Types.h>
#include <cstdint>
#include <expected>

namespace BECore {

    class IRenderer;
    class ShaderLibrary;

    /**
     * @brief The pass that stretches a 3D picture drawn below the output's size over the output
     *
     * Knows no scene: Renderer3D has whatever would write the output write ColorTarget() instead, then calls Record(). Owns that target (of
     * `ColorFormat::Output` and the scaled size) and the pipeline; both are made only when missing or when the size changed. Main thread, with
     * the device of Prepare(); call Reset() before the renderer is destroyed.
     */
    class UpscalePass {
    public:
        /// Whether @p scale draws below the output's size: above 0 and below 1 (a NaN is not)
        [[nodiscard]] static bool IsScaled(float scale) {
            return scale > 0.0f && scale < 1.0f;
        }

        /**
         * @brief Makes or keeps the pipeline and the target for an output of @p width x @p height drawn at @p scale, for which IsScaled() holds
         *
         * A side of the target is that of the output times the scale, rounded, and at least 1.
         * @return why the pass cannot run: a pipeline or a target the device refuses. Nothing is recorded by it either way.
         */
        [[nodiscard]] std::expected<void, String> Prepare(IRenderer& renderer, IGpuDevice& device, uint32_t width, uint32_t height, float scale);

        /// The target to draw the picture into; its size is the size the picture is drawn at. Valid after a successful Prepare()
        [[nodiscard]] IRenderTarget& ColorTarget() const {
            return *_target;
        }

        /// Records the pass that draws ColorTarget() over the whole of @p outputPass.target, which is @p width x @p height (its `colorLoadOp`
        /// and `depth` are not read: the pass clears, since the picture replaces the target). Valid after a successful Prepare()
        void Record(IGpuDevice& device, const PassDesc& outputPass, uint32_t width, uint32_t height);

        /// Lets go of the target, keeps the pipeline
        void Release() {
            _target = {};
        }

        /// Makes the pipeline of a shader replaced after @p seenRevision anew, as Renderer3D does its own
        void FollowShaderReplacements(IGpuDevice& device, const ShaderLibrary& library, uint64_t seenRevision);

        /// Lets go of the target and the pipeline
        void Reset() {
            _target = {};
            _pipeline = {};
        }

        /// The description of the pipeline of the pass: the output's format, a full-screen triangle, no depth and no constants
        [[nodiscard]] static PipelineDesc MakePipelineDesc();

    private:
        IntrusivePtr<IGpuPipeline> _pipeline;
        IntrusivePtr<IRenderTarget> _target;
    };

}  // namespace BECore
