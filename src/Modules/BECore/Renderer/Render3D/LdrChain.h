#pragma once

#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Renderer/Gpu/IGpuDevice.h>
#include <BECore/Renderer/IRenderTarget.h>
#include <BECore/Renderer/ITexture.h>
#include <BECore/Renderer/Render3D/PostSettings.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <cstdint>
#include <expected>

namespace BECore {

    class IRenderer;
    class ShaderLibrary;

    /// The passes of the LDR steps after the tonemap, each a pipeline of its own; the three grades are one source over different defines
    CORE_ENUM(LdrPass, uint8_t,
              Fxaa,              ///< the edge smoothing
              GradeLut,          ///< the colour lookup table alone
              GradeVignette,     ///< the vignette alone
              GradeLutVignette)  ///< the table, then the vignette, in one pass

    /**
     * @brief The steps that follow the tonemap, on the 8-bit picture: the colour grade (the lookup table and the vignette in one pass), then FXAA
     *
     * Knows no scene; PostChain owns it. FXAA comes last because it reads display values, so a grade or a vignette that moves the contrast of an
     * edge is seen by it. The steps that are on make a path of full-screen passes over targets of `ColorFormat::Output` at the picture's size,
     * and the tonemap pass writes the first target (FirstTarget()):
     *
     * - grade alone, or FXAA alone: that pass reads the first target and writes the output;
     * - grade and FXAA: the grade reads the first target and writes the second, FXAA reads the second and writes the output.
     *
     * The last pass writes the target of the `outputPass` of Record(), clearing it: the triangle replaces every pixel. With no step on there is no
     * target, no pass and no pipeline, and the tonemap writes the output itself. Each pass reads its source at slot 0 (the sampler decodes the 8-bit
     * sRGB, so a shader sees linear light) and writes linear light; the target encodes. Main thread, with the device of Prepare(); call Reset()
     * before the renderer is destroyed.
     */
    class LdrChain {
    public:
        /// Whether @p settings ask for a step after the clamps of Prepare(): FXAA, a vignette of a strength above 0, a table of the shape of `IsLutStrip()` of a strength above 0
        [[nodiscard]] static bool AnyStepOn(const LdrSettings& settings);

        /**
         * @brief Makes or keeps the pipelines and the targets for an output of @p width x @p height and @p settings
         *
         * Out-of-range values are clamped: a vignette strength is 0 to 1 (not a number is off), its radius 0 to 1 (not a number is 0.5), the table's
         * strength 0 to 1, and a table that is no strip, or of a strength not above 0, is no table. The pipelines of the passes the steps need are
         * made when first needed and kept. The targets are made when missing or when the size changed, and the ones the steps no longer need are
         * let go of. Allocates only then.
         *
         * @return why the chain cannot run: no step is on (AnyStepOn() is false; everything is let go of), no size, a pipeline or a target the
         * device refuses (the targets are let go of). Nothing is recorded by it either way.
         */
        [[nodiscard]] std::expected<void, String> Prepare(IRenderer& renderer, IGpuDevice& device, uint32_t width, uint32_t height, const LdrSettings& settings);

        /// The target the tonemap pass writes; valid after a successful Prepare()
        [[nodiscard]] IRenderTarget& FirstTarget() const {
            return *_first;
        }

        /// Records the passes of the steps, after the tonemap pass into FirstTarget(); the last writes @p outputPass.target (its `colorLoadOp` and `depth` are not read); valid after a successful
        /// Prepare()
        void Record(IGpuDevice& device, const PassDesc& outputPass);

        /// Lets go of the targets and the table, keeps the pipelines
        void Release();

        /// Makes the pipelines of shaders replaced after @p seenRevision anew, as Renderer3D does its own
        void FollowShaderReplacements(IGpuDevice& device, const ShaderLibrary& library, uint64_t seenRevision);

        /// Lets go of the targets and the pipelines
        void Reset();

        /// The description of the pipeline of @p pass: the output's format, a full-screen triangle, no depth
        [[nodiscard]] static PipelineDesc MakePipelineDesc(LdrPass pass);

    private:
        /// The settings after the clamps
        struct Steps {
            bool fxaa = false;
            bool lut = false;
            bool vignette = false;
            float lutStrength = 0.0f;
            float vignetteStrength = 0.0f;
            float vignetteRadius = 0.5f;

            [[nodiscard]] bool Grade() const {
                return lut || vignette;
            }
            [[nodiscard]] bool Any() const {
                return fxaa || Grade();
            }
            [[nodiscard]] LdrPass GradePass() const;
        };

        [[nodiscard]] static Steps Clamp(const LdrSettings& settings);

        static constexpr size_t kPassCount = EnumUtils<LdrPass>::Count();

        Array<IntrusivePtr<IGpuPipeline>, kPassCount> _pipelines;  ///< by LdrPass
        IntrusivePtr<IRenderTarget> _first;                        ///< what the tonemap writes
        IntrusivePtr<IRenderTarget> _second;                       ///< what the grade writes when FXAA follows it
        IntrusivePtr<ITexture> _lutTexture;
        Steps _steps;  ///< the clamped settings of the last Prepare()
        float _lutSize = 0.0f;
        uint32_t _width = 0;  ///< the picture's size the targets were made for
        uint32_t _height = 0;
    };

}  // namespace BECore
