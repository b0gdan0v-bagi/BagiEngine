#pragma once

#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Renderer/Gpu/IGpuDevice.h>
#include <BECore/Types/Types.h>
#include <cstdint>

namespace BECore {

    class ShaderLibrary;

    /*
     * The lifecycle of a pass that owns pipelines (those of Renderer3D and its post chain), all on the main thread:
     * - Prepare() makes what a picture needs and is missing or of another size, and says why it cannot; it records nothing.
     * - Record() (PostChain: Resolve()) draws, after a Prepare() that succeeded, on its device.
     * - Release() lets go of what is made for a picture (targets, textures) and keeps the pipelines.
     * - FollowShaderReplacements() remakes, by the functions below, the pipelines of shaders replaced after a revision.
     * - Reset() lets go of everything; it is to be called before the renderer is destroyed.
     */

    /**
     * @brief Makes @p pipeline from @p desc unless it is made already
     *
     * A refusal leaves the pointer empty, so the next call asks again. Its error names @p owner, the shader and the device's reason.
     */
    [[nodiscard]] std::expected<void, String> MakePipelineOnce(IGpuDevice& device, const PipelineDesc& desc, IntrusivePtr<IGpuPipeline>& pipeline, StringView owner);

    /**
     * @brief Makes @p pipeline anew from its own description when `ShaderLibrary::Replace` replaced its shader after @p seenRevision
     *
     * A device that refuses the new one leaves the old, which is logged. An empty pointer stays empty. Call it once for a move of
     * `ShaderLibrary::GetRevision()`, so that a refusal is logged once.
     */
    void RemakeIfShaderReplaced(IGpuDevice& device, const ShaderLibrary& library, uint64_t seenRevision, IntrusivePtr<IGpuPipeline>& pipeline);

    /// The same for each of @p pipelines
    void RemakeIfShaderReplaced(IGpuDevice& device, const ShaderLibrary& library, uint64_t seenRevision, Span<IntrusivePtr<IGpuPipeline>> pipelines);

}  // namespace BECore
