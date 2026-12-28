#include "PipelineRemake.h"

#include <BECore/Logger/LogEvent.h>
#include <BECore/Renderer/Shader/ShaderLibrary.h>

namespace BECore {

    std::expected<void, String> MakePipelineOnce(IGpuDevice& device, const PipelineDesc& desc, IntrusivePtr<IGpuPipeline>& pipeline, StringView owner) {
        if (pipeline) {
            return {};
        }
        std::expected<IntrusivePtr<IGpuPipeline>, String> made = device.CreatePipeline(desc);
        if (!made) {
            return std::unexpected(Format("{}: the pipeline {} was refused: {}", owner, desc.shader.ToStringView(), made.error()));
        }
        pipeline = std::move(*made);
        return {};
    }

    void RemakeIfShaderReplaced(IGpuDevice& device, const ShaderLibrary& library, uint64_t seenRevision, IntrusivePtr<IGpuPipeline>& pipeline) {
        if (!pipeline || library.GetRevision(pipeline->GetDesc().shader) <= seenRevision) {
            return;
        }
        std::expected<IntrusivePtr<IGpuPipeline>, String> made = device.CreatePipeline(pipeline->GetDesc());
        if (!made) {
            LOG_ERROR("Renderer: the pipeline {} was refused with its new shader, the one before stays: {}", pipeline->GetDesc().shader.ToStringView(), made.error());
            return;
        }
        pipeline = std::move(*made);
    }

    void RemakeIfShaderReplaced(IGpuDevice& device, const ShaderLibrary& library, uint64_t seenRevision, Span<IntrusivePtr<IGpuPipeline>> pipelines) {
        for (IntrusivePtr<IGpuPipeline>& pipeline : pipelines) {
            RemakeIfShaderReplaced(device, library, seenRevision, pipeline);
        }
    }

}  // namespace BECore
