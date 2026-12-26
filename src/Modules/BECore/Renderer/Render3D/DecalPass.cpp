#include "DecalPass.h"

#include <BECore/Renderer/Render3D/Renderer3DConstants.h>

namespace BECore {

    PipelineDesc DecalPass::MakePipelineDesc(bool shadowed, BlendMode blend, ColorFormat format) {
        PipelineDesc desc;
        desc.shader = ShaderIds::decal3D;
        if (shadowed) {
            desc.shader = ShaderIds::decal3DShadowed;
        }
        desc.vertexLayout = MakeDecalBoxLayout();
        desc.instanceLayout = MakeDecalInstanceLayout();
        desc.cullMode = CullMode::Front;
        desc.blend = blend;
        desc.colorFormat = format;
        desc.frameConstantsSize = sizeof(LitFrameConstants);
        desc.drawConstantsSize = sizeof(DecalDrawConstants);
        desc.debugName = desc.shader;
        return desc;
    }

}  // namespace BECore
