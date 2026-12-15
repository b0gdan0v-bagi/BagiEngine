#include "BloomChain.h"

#include <BECore/Renderer/Render3D/Renderer3DConstants.h>

namespace BECore {

    namespace {

        constexpr uint32_t kPositionLocation = 0;

    }  // namespace

    PipelineDesc BloomChain::MakePipelineDesc(BloomStep step) {
        PipelineDesc desc;
        switch (step) {
            case BloomStep::Threshold:
                desc.shader = PoolString(ShaderIds::bloomThreshold);
                desc.frameConstantsSize = sizeof(BloomThresholdConstants);
                break;
            case BloomStep::Downsample:
                desc.shader = PoolString(ShaderIds::bloomDownsample);
                desc.frameConstantsSize = sizeof(BloomSampleConstants);
                break;
            case BloomStep::Upsample:
                desc.shader = PoolString(ShaderIds::bloomUpsample);
                desc.frameConstantsSize = sizeof(BloomSampleConstants);
                desc.blend = BlendMode::Add;
                break;
        }
        desc.colorFormat = ColorFormat::Rgba16Float;
        desc.vertexLayout.stride = sizeof(Vec2);
        desc.vertexLayout.AddAttribute(kPositionLocation, VertexFormat::Float2, 0);
        desc.debugName = desc.shader;
        return desc;
    }

}  // namespace BECore
