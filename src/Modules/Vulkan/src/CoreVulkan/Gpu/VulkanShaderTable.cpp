#include "VulkanShaderTable.h"

#include <lit3d_frag_spv.h>
#include <lit3d_shadowed_frag_spv.h>
#include <lit3d_shadowed_vert_spv.h>
#include <lit3d_vert_spv.h>
#include <shadow_depth3d_vert_spv.h>

namespace BECore {

    const VulkanShaderInfo* FindVulkanShader(ShaderId id) {
        static const VulkanShaderInfo lit3D{
            .declared = FindShaderInterface(ShaderIds::lit3D),
            .vertex = {kLit3DVertSpv, kLit3DVertSpvSize},
            .fragment = {kLit3DFragSpv, kLit3DFragSpvSize},
        };
        static const VulkanShaderInfo lit3DShadowed{
            .declared = FindShaderInterface(ShaderIds::lit3DShadowed),
            .vertex = {kLit3DShadowedVertSpv, kLit3DShadowedVertSpvSize},
            .fragment = {kLit3DShadowedFragSpv, kLit3DShadowedFragSpvSize},
        };
        static const VulkanShaderInfo shadowDepth3D{
            .declared = FindShaderInterface(ShaderIds::shadowDepth3D),
            .vertex = {kShadowDepth3DVertSpv, kShadowDepth3DVertSpvSize},
        };
        if (id == ShaderIds::lit3D) {
            return &lit3D;
        }
        if (id == ShaderIds::lit3DShadowed) {
            return &lit3DShadowed;
        }
        return id == ShaderIds::shadowDepth3D ? &shadowDepth3D : nullptr;
    }

}  // namespace BECore
