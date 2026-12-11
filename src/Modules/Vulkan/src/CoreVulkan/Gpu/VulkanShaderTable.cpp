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
#include <lit3d_skinned_frag_spv.h>
#include <lit3d_skinned_shadowed_frag_spv.h>
#include <lit3d_skinned_shadowed_vert_spv.h>
#include <lit3d_skinned_vert_spv.h>
#include <lit3d_surface_instanced_frag_spv.h>
#include <lit3d_surface_instanced_vert_spv.h>
#include <lit3d_surface_shadowed_instanced_frag_spv.h>
#include <lit3d_surface_shadowed_instanced_vert_spv.h>
#include <lit3d_vert_spv.h>
#include <shadow_depth3d_instanced_vert_spv.h>
#include <shadow_depth3d_skinned_vert_spv.h>
#include <shadow_depth3d_vert_spv.h>

namespace BECore {

    const VulkanShaderInfo* FindVulkanShader(ShaderId id) {
        static const VulkanShaderInfo lit3D{
            .declared = FindShaderInterface(ShaderIds::lit3D).value_or(ShaderInterface{}),
            .vertex = {kLit3DVertSpv, kLit3DVertSpvSize},
            .fragment = {kLit3DFragSpv, kLit3DFragSpvSize},
        };
        static const VulkanShaderInfo lit3DShadowed{
            .declared = FindShaderInterface(ShaderIds::lit3DShadowed).value_or(ShaderInterface{}),
            .vertex = {kLit3DShadowedVertSpv, kLit3DShadowedVertSpvSize},
            .fragment = {kLit3DShadowedFragSpv, kLit3DShadowedFragSpvSize},
        };
        static const VulkanShaderInfo shadowDepth3D{
            .declared = FindShaderInterface(ShaderIds::shadowDepth3D).value_or(ShaderInterface{}),
            .vertex = {kShadowDepth3DVertSpv, kShadowDepth3DVertSpvSize},
        };
        static const VulkanShaderInfo lit3DInstanced{
            .declared = FindShaderInterface(ShaderIds::lit3DInstanced).value_or(ShaderInterface{}),
            .vertex = {kLit3DInstancedVertSpv, kLit3DInstancedVertSpvSize},
            .fragment = {kLit3DInstancedFragSpv, kLit3DInstancedFragSpvSize},
        };
        static const VulkanShaderInfo lit3DShadowedInstanced{
            .declared = FindShaderInterface(ShaderIds::lit3DShadowedInstanced).value_or(ShaderInterface{}),
            .vertex = {kLit3DShadowedInstancedVertSpv, kLit3DShadowedInstancedVertSpvSize},
            .fragment = {kLit3DShadowedInstancedFragSpv, kLit3DShadowedInstancedFragSpvSize},
        };
        static const VulkanShaderInfo lit3DSurfaceInstanced{
            .declared = FindShaderInterface(ShaderIds::lit3DSurfaceInstanced).value_or(ShaderInterface{}),
            .vertex = {kLit3DSurfaceInstancedVertSpv, kLit3DSurfaceInstancedVertSpvSize},
            .fragment = {kLit3DSurfaceInstancedFragSpv, kLit3DSurfaceInstancedFragSpvSize},
        };
        static const VulkanShaderInfo lit3DSurfaceShadowedInstanced{
            .declared = FindShaderInterface(ShaderIds::lit3DSurfaceShadowedInstanced).value_or(ShaderInterface{}),
            .vertex = {kLit3DSurfaceShadowedInstancedVertSpv, kLit3DSurfaceShadowedInstancedVertSpvSize},
            .fragment = {kLit3DSurfaceShadowedInstancedFragSpv, kLit3DSurfaceShadowedInstancedFragSpvSize},
        };
        static const VulkanShaderInfo lit3DSkinned{
            .declared = FindShaderInterface(ShaderIds::lit3DSkinned).value_or(ShaderInterface{}),
            .vertex = {kLit3DSkinnedVertSpv, kLit3DSkinnedVertSpvSize},
            .fragment = {kLit3DSkinnedFragSpv, kLit3DSkinnedFragSpvSize},
        };
        static const VulkanShaderInfo shadowDepth3DInstanced{
            .declared = FindShaderInterface(ShaderIds::shadowDepth3DInstanced).value_or(ShaderInterface{}),
            .vertex = {kShadowDepth3DInstancedVertSpv, kShadowDepth3DInstancedVertSpvSize},
        };
        static const VulkanShaderInfo lit3DSkinnedShadowed{
            .declared = FindShaderInterface(ShaderIds::lit3DSkinnedShadowed).value_or(ShaderInterface{}),
            .vertex = {kLit3DSkinnedShadowedVertSpv, kLit3DSkinnedShadowedVertSpvSize},
            .fragment = {kLit3DSkinnedShadowedFragSpv, kLit3DSkinnedShadowedFragSpvSize},
        };
        static const VulkanShaderInfo shadowDepth3DSkinned{
            .declared = FindShaderInterface(ShaderIds::shadowDepth3DSkinned).value_or(ShaderInterface{}),
            .vertex = {kShadowDepth3DSkinnedVertSpv, kShadowDepth3DSkinnedVertSpvSize},
        };
        static const VulkanShaderInfo draw2D{
            .declared = FindShaderInterface(ShaderIds::draw2D).value_or(ShaderInterface{}),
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
        if (id == ShaderIds::lit3DSurfaceInstanced) {
            return &lit3DSurfaceInstanced;
        }
        if (id == ShaderIds::lit3DSurfaceShadowedInstanced) {
            return &lit3DSurfaceShadowedInstanced;
        }
        if (id == ShaderIds::lit3DSkinned) {
            return &lit3DSkinned;
        }
        if (id == ShaderIds::lit3DSkinnedShadowed) {
            return &lit3DSkinnedShadowed;
        }
        if (id == ShaderIds::shadowDepth3DSkinned) {
            return &shadowDepth3DSkinned;
        }
        if (id == ShaderIds::shadowDepth3DInstanced) {
            return &shadowDepth3DInstanced;
        }
        return id == ShaderIds::shadowDepth3D ? &shadowDepth3D : nullptr;
    }

}  // namespace BECore
