#include "ShaderInterface.h"

#include <BECore/Renderer/Gpu/GpuPainter2D.h>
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
        constexpr Array<uint32_t, 9> kLit3DInstancedLocations{kVertex3DPositionLocation,  kVertex3DNormalLocation,    kVertex3DUvLocation,   kInstanceModelLocation, kInstanceModelLocation + 1,
                                                              kInstanceModelLocation + 2, kInstanceModelLocation + 3, kInstanceTintLocation, kInstanceUvRectLocation};
        constexpr Array<uint32_t, 5> kShadowDepth3DInstancedLocations{kVertex3DPositionLocation, kInstanceModelLocation, kInstanceModelLocation + 1, kInstanceModelLocation + 2,
                                                                      kInstanceModelLocation + 3};
        constexpr Array<uint32_t, 3> kDraw2DVertexLocations{kDraw2DPositionLocation, kDraw2DColorLocation, kDraw2DUvLocation};
        constexpr uint32_t kDraw2DTextureSlots = 1;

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
        static const ShaderInterface lit3DInstanced{
            .frameConstantsSize = sizeof(FrameConstants),
            .vertexLocations = {kLit3DInstancedLocations.data(), kLit3DInstancedLocations.size()},
            .textureSlots = kLit3DTextureSlots,
        };
        static const ShaderInterface lit3DShadowedInstanced{
            .frameConstantsSize = sizeof(ShadowedFrameConstants),
            .vertexLocations = {kLit3DInstancedLocations.data(), kLit3DInstancedLocations.size()},
            .textureSlots = kLit3DShadowedTextureSlots,
        };
        static const ShaderInterface shadowDepth3DInstanced{
            .frameConstantsSize = sizeof(ShadowPassConstants),
            .vertexLocations = {kShadowDepth3DInstancedLocations.data(), kShadowDepth3DInstancedLocations.size()},
            .fragmentStage = false,
        };
        static const ShaderInterface draw2D{
            .frameConstantsSize = sizeof(Draw2DConstants),
            .vertexLocations = {kDraw2DVertexLocations.data(), kDraw2DVertexLocations.size()},
            .textureSlots = kDraw2DTextureSlots,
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
