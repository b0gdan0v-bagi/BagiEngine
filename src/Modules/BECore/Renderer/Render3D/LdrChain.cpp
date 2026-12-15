#include "LdrChain.h"

#include <BECore/Renderer/Render3D/FullScreenPass.h>
#include <BECore/Renderer/Render3D/Renderer3DConstants.h>

namespace BECore {

    PipelineDesc LdrChain::MakePipelineDesc(LdrPass pass) {
        switch (pass) {
            case LdrPass::Fxaa:
                return MakeFullScreenPipelineDesc(PoolString(ShaderIds::fxaa), sizeof(FxaaConstants), ColorFormat::Output, BlendMode::Alpha);
            case LdrPass::GradeLut:
                return MakeFullScreenPipelineDesc(PoolString(ShaderIds::colorGradeLut), sizeof(GradeConstants), ColorFormat::Output, BlendMode::Alpha);
            case LdrPass::GradeVignette:
                return MakeFullScreenPipelineDesc(PoolString(ShaderIds::colorGradeVignette), sizeof(GradeConstants), ColorFormat::Output, BlendMode::Alpha);
            case LdrPass::GradeLutVignette:
                break;
        }
        return MakeFullScreenPipelineDesc(PoolString(ShaderIds::colorGradeLutVignette), sizeof(GradeConstants), ColorFormat::Output, BlendMode::Alpha);
    }

}  // namespace BECore
