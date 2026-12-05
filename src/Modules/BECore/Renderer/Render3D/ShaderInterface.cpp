#include "ShaderInterface.h"

#include <BECore/Renderer/Render3D/Renderer3DConstants.h>
#include <BECore/Renderer/Render3D/Vertex3D.h>

namespace BECore {

    namespace {

        constexpr Array<uint32_t, 3> kLit3DVertexLocations{kVertex3DPositionLocation, kVertex3DNormalLocation, kVertex3DUvLocation};
        constexpr uint32_t kLit3DTextureSlots = 1;
        constexpr uint32_t kLit3DShadowedTextureSlots = 2;
        static_assert(std::max(kLit3DTextureSlots, kLit3DShadowedTextureSlots) <= kMaxShaderTextureSlots, "kMaxShaderTextureSlots covers every shader");
        static_assert(kMaxShaderTextureSlots <= kMaxTextureSlots, "a shader declares no slot the interface of the device lacks");
        constexpr Array<uint32_t, 1> kShadowDepth3DVertexLocations{kVertex3DPositionLocation};

    }  // namespace

    const ShaderInterface* FindShaderInterface(ShaderId id) {
        static const ShaderInterface lit3D{
            .frameConstantsSize = sizeof(FrameConstants),
            .drawConstantsSize = sizeof(DrawConstants),
            .vertexLocations = {kLit3DVertexLocations.data(), kLit3DVertexLocations.size()},
            .textureSlots = kLit3DTextureSlots,
        };
        static const ShaderInterface lit3DShadowed{
            .frameConstantsSize = sizeof(ShadowedFrameConstants),
            .drawConstantsSize = sizeof(DrawConstants),
            .vertexLocations = {kLit3DVertexLocations.data(), kLit3DVertexLocations.size()},
            .textureSlots = kLit3DShadowedTextureSlots,
        };
        static const ShaderInterface shadowDepth3D{
            .frameConstantsSize = sizeof(ShadowPassConstants),
            .drawConstantsSize = sizeof(DrawConstants),
            .vertexLocations = {kShadowDepth3DVertexLocations.data(), kShadowDepth3DVertexLocations.size()},
            .fragmentStage = false,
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
