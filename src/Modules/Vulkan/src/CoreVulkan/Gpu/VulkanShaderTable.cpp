#include "VulkanShaderTable.h"

#include <draw2d_frag_spv.h>
#include <draw2d_vert_spv.h>
#include <lit3d_frag_spv.h>
#include <lit3d_instanced_frag_spv.h>
#include <lit3d_instanced_vert_spv.h>
#include <lit3d_shadowed_frag_spv.h>
#include <lit3d_shadowed_instanced_frag_spv.h>
#include <lit3d_shadowed_instanced_vert_spv.h>
#include <lit3d_shadowed_vert_spv.h>
#include <lit3d_vert_spv.h>
#include <shadow_depth3d_instanced_vert_spv.h>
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
        static const VulkanShaderInfo lit3DInstanced{
            .declared = FindShaderInterface(ShaderIds::lit3DInstanced),
            .vertex = {kLit3DInstancedVertSpv, kLit3DInstancedVertSpvSize},
            .fragment = {kLit3DInstancedFragSpv, kLit3DInstancedFragSpvSize},
        };
        static const VulkanShaderInfo lit3DShadowedInstanced{
            .declared = FindShaderInterface(ShaderIds::lit3DShadowedInstanced),
            .vertex = {kLit3DShadowedInstancedVertSpv, kLit3DShadowedInstancedVertSpvSize},
            .fragment = {kLit3DShadowedInstancedFragSpv, kLit3DShadowedInstancedFragSpvSize},
        };
        static const VulkanShaderInfo shadowDepth3DInstanced{
            .declared = FindShaderInterface(ShaderIds::shadowDepth3DInstanced),
            .vertex = {kShadowDepth3DInstancedVertSpv, kShadowDepth3DInstancedVertSpvSize},
        };
        static const VulkanShaderInfo draw2D{
            .declared = FindShaderInterface(ShaderIds::draw2D),
            .vertex = {kDraw2DVertSpv, kDraw2DVertSpvSize},
            .fragment = {kDraw2DFragSpv, kDraw2DFragSpvSize},
        };
        if (id == ShaderIds::draw2D) {
            return &draw2D;
        }
        if (id == ShaderIds::lit3D) {
            return &lit3D;
        }
        if (id == ShaderIds::lit3DShadowed) {
            return &lit3DShadowed;
        }
        if (id == ShaderIds::lit3DInstanced) {
            return &lit3DInstanced;
        }
        if (id == ShaderIds::lit3DShadowedInstanced) {
            return &lit3DShadowedInstanced;
        }
        if (id == ShaderIds::shadowDepth3DInstanced) {
            return &shadowDepth3DInstanced;
        }
        return id == ShaderIds::shadowDepth3D ? &shadowDepth3D : nullptr;
    }

}  // namespace BECore
