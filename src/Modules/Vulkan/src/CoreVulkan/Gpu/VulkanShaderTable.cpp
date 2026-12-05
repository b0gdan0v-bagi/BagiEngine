#include "VulkanShaderTable.h"

#include <BECore/Renderer/Render3D/Renderer3DConstants.h>
#include <BECore/Renderer/Render3D/Vertex3D.h>
#include <lit3d_frag_spv.h>
#include <lit3d_shadowed_frag_spv.h>
#include <lit3d_shadowed_vert_spv.h>
#include <lit3d_vert_spv.h>
#include <shadow_depth3d_vert_spv.h>

namespace BECore {

    namespace {

        constexpr Array<uint32_t, 3> kLit3DVertexLocations{kVertex3DPositionLocation, kVertex3DNormalLocation, kVertex3DUvLocation};
        constexpr uint32_t kLit3DTextureSlots = 1;
        constexpr uint32_t kLit3DShadowedTextureSlots = 2;
        static_assert(std::max(kLit3DTextureSlots, kLit3DShadowedTextureSlots) <= kVulkanMaxTextureSlots, "a shader with more slots needs more bound sets than a device guarantees");
        constexpr Array<uint32_t, 1> kShadowDepth3DVertexLocations{kVertex3DPositionLocation};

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
        static const VulkanShaderInfo lit3DShadowed{
            .vertex = {kLit3DShadowedVertSpv, kLit3DShadowedVertSpvSize},
            .fragment = {kLit3DShadowedFragSpv, kLit3DShadowedFragSpvSize},
            .frameConstantsSize = sizeof(ShadowedFrameConstants),
            .drawConstantsSize = sizeof(DrawConstants),
            .vertexLocations = {kLit3DVertexLocations.data(), kLit3DVertexLocations.size()},
            .textureSlots = kLit3DShadowedTextureSlots,
        };
        static const VulkanShaderInfo shadowDepth3D{
            .vertex = {kShadowDepth3DVertSpv, kShadowDepth3DVertSpvSize},
            .frameConstantsSize = sizeof(ShadowPassConstants),
            .drawConstantsSize = sizeof(DrawConstants),
            .vertexLocations = {kShadowDepth3DVertexLocations.data(), kShadowDepth3DVertexLocations.size()},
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
