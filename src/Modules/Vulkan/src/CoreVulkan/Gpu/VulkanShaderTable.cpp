#include "VulkanShaderTable.h"

#include <BECore/Renderer/Render3D/Renderer3DConstants.h>
#include <BECore/Renderer/Render3D/Vertex3D.h>
#include <lit3d_frag_spv.h>
#include <lit3d_vert_spv.h>

namespace BECore {

    namespace {

        constexpr Array<uint32_t, 3> kLit3DVertexLocations{kVertex3DPositionLocation, kVertex3DNormalLocation, kVertex3DUvLocation};
        constexpr uint32_t kLit3DTextureSlots = 1;
        static_assert(kLit3DTextureSlots <= kVulkanMaxTextureSlots, "a shader with more slots needs more bound sets than a device guarantees");

    }  // namespace

    const VulkanShaderInfo* FindVulkanShader(ShaderId id) {
        static const VulkanShaderInfo lit3D{
            .vertex = {kLit3DVertSpv, kLit3DVertSpvSize},
            .fragment = {kLit3DFragSpv, kLit3DFragSpvSize},
            .frameConstantsSize = sizeof(FrameConstants),
            .drawConstantsSize = sizeof(DrawConstants),
            .vertexLocations = {kLit3DVertexLocations.data(), kLit3DVertexLocations.size()},
            .textureSlots = kLit3DTextureSlots,
        };
        return id == ShaderIds::lit3D ? &lit3D : nullptr;
    }

}  // namespace BECore
