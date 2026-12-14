#pragma once

#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Renderer/Gpu/IGpuDevice.h>
#include <cstdint>

namespace BECore {

    class ShaderLibrary;

    /**
     * @brief Makes @p pipeline anew from its own description when `ShaderLibrary::Replace` replaced its shader after @p seenRevision
     *
     * A device that refuses the new one leaves the old, which is logged. An empty pointer stays empty. Call it once for a move of
     * `ShaderLibrary::GetRevision()`, so that a refusal is logged once.
     */
    void RemakeIfShaderReplaced(IGpuDevice& device, const ShaderLibrary& library, uint64_t seenRevision, IntrusivePtr<IGpuPipeline>& pipeline);

}  // namespace BECore
