#include "PipelineRemake.h"

#include <BECore/Logger/LogEvent.h>
#include <BECore/Renderer/Shader/ShaderLibrary.h>

namespace BECore {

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

}  // namespace BECore
