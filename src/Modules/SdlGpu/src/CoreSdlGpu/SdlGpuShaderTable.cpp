#include "SdlGpuShaderTable.h"

#include <SDL3/SDL_gpu.h>
#include <sdl_draw2d_frag_spv.h>
#include <sdl_draw2d_vert_spv.h>
#include <sdl_empty_frag_spv.h>
#include <sdl_lit3d_frag_spv.h>
#include <sdl_lit3d_instanced_frag_spv.h>
#include <sdl_lit3d_instanced_vert_spv.h>
#include <sdl_lit3d_shadowed_frag_spv.h>
#include <sdl_lit3d_shadowed_instanced_frag_spv.h>
#include <sdl_lit3d_shadowed_instanced_vert_spv.h>
#include <sdl_lit3d_shadowed_vert_spv.h>
#include <sdl_lit3d_skinned_frag_spv.h>
#include <sdl_lit3d_skinned_shadowed_frag_spv.h>
#include <sdl_lit3d_skinned_shadowed_vert_spv.h>
#include <sdl_lit3d_skinned_vert_spv.h>
#include <sdl_lit3d_surface_instanced_frag_spv.h>
#include <sdl_lit3d_surface_instanced_vert_spv.h>
#include <sdl_lit3d_surface_shadowed_instanced_frag_spv.h>
#include <sdl_lit3d_surface_shadowed_instanced_vert_spv.h>
#include <sdl_lit3d_vert_spv.h>
#include <sdl_shadow_depth3d_instanced_vert_spv.h>
#include <sdl_shadow_depth3d_skinned_vert_spv.h>
#include <sdl_shadow_depth3d_vert_spv.h>
#if defined(__APPLE__)
#include <sdl_draw2d_frag_msl.h>
#include <sdl_draw2d_vert_msl.h>
#include <sdl_empty_frag_msl.h>
#include <sdl_lit3d_frag_msl.h>
#include <sdl_lit3d_instanced_frag_msl.h>
#include <sdl_lit3d_instanced_vert_msl.h>
#include <sdl_lit3d_shadowed_frag_msl.h>
#include <sdl_lit3d_shadowed_instanced_frag_msl.h>
#include <sdl_lit3d_shadowed_instanced_vert_msl.h>
#include <sdl_lit3d_shadowed_vert_msl.h>
#include <sdl_lit3d_skinned_frag_msl.h>
#include <sdl_lit3d_skinned_shadowed_frag_msl.h>
#include <sdl_lit3d_skinned_shadowed_vert_msl.h>
#include <sdl_lit3d_skinned_vert_msl.h>
#include <sdl_lit3d_surface_instanced_frag_msl.h>
#include <sdl_lit3d_surface_instanced_vert_msl.h>
#include <sdl_lit3d_surface_shadowed_instanced_frag_msl.h>
#include <sdl_lit3d_surface_shadowed_instanced_vert_msl.h>
#include <sdl_lit3d_vert_msl.h>
#include <sdl_shadow_depth3d_instanced_vert_msl.h>
#include <sdl_shadow_depth3d_skinned_vert_msl.h>
#include <sdl_shadow_depth3d_vert_msl.h>
#endif

namespace BECore {

    namespace {

        constexpr const char* kSpirvEntryPoint = "main";
        constexpr const char* kMetalVertexEntryPoint = "vsMain";
        constexpr const char* kMetalFragmentEntryPoint = "fsMain";

        /// The code of both stages of a shader in one form
        struct StageCodes {
            Span<const uint8_t> vertex;
            Span<const uint8_t> fragment;
        };

        template <size_t TWords>
        Span<const uint8_t> Spirv(const uint32_t (&words)[TWords]) {
            return {reinterpret_cast<const uint8_t*>(words), sizeof(words)};
        }

        Optional<StageCodes> FindSpirv(ShaderId id) {
            if (id == ShaderIds::draw2D) {
                return StageCodes{Spirv(kSdlDraw2DVertSpv), Spirv(kSdlDraw2DFragSpv)};
            }
            if (id == ShaderIds::lit3D) {
                return StageCodes{Spirv(kSdlLit3DVertSpv), Spirv(kSdlLit3DFragSpv)};
            }
            if (id == ShaderIds::lit3DShadowed) {
                return StageCodes{Spirv(kSdlLit3DShadowedVertSpv), Spirv(kSdlLit3DShadowedFragSpv)};
            }
            if (id == ShaderIds::shadowDepth3D) {
                return StageCodes{Spirv(kSdlShadowDepth3DVertSpv), Spirv(kSdlEmptyFragSpv)};
            }
            if (id == ShaderIds::lit3DInstanced) {
                return StageCodes{Spirv(kSdlLit3DInstancedVertSpv), Spirv(kSdlLit3DInstancedFragSpv)};
            }
            if (id == ShaderIds::lit3DShadowedInstanced) {
                return StageCodes{Spirv(kSdlLit3DShadowedInstancedVertSpv), Spirv(kSdlLit3DShadowedInstancedFragSpv)};
            }
            if (id == ShaderIds::lit3DSurfaceInstanced) {
                return StageCodes{Spirv(kSdlLit3DSurfaceInstancedVertSpv), Spirv(kSdlLit3DSurfaceInstancedFragSpv)};
            }
            if (id == ShaderIds::lit3DSurfaceShadowedInstanced) {
                return StageCodes{Spirv(kSdlLit3DSurfaceShadowedInstancedVertSpv), Spirv(kSdlLit3DSurfaceShadowedInstancedFragSpv)};
            }
            if (id == ShaderIds::lit3DSkinned) {
                return StageCodes{Spirv(kSdlLit3DSkinnedVertSpv), Spirv(kSdlLit3DSkinnedFragSpv)};
            }
            if (id == ShaderIds::shadowDepth3DInstanced) {
                return StageCodes{Spirv(kSdlShadowDepth3DInstancedVertSpv), Spirv(kSdlEmptyFragSpv)};
            }
            if (id == ShaderIds::lit3DSkinnedShadowed) {
                return StageCodes{Spirv(kSdlLit3DSkinnedShadowedVertSpv), Spirv(kSdlLit3DSkinnedShadowedFragSpv)};
            }
            if (id == ShaderIds::shadowDepth3DSkinned) {
                return StageCodes{Spirv(kSdlShadowDepth3DSkinnedVertSpv), Spirv(kSdlEmptyFragSpv)};
            }
            return {};
        }

#if defined(__APPLE__)
        Optional<StageCodes> FindMetal(ShaderId id) {
            if (id == ShaderIds::draw2D) {
                return StageCodes{{kSdlDraw2DVertMsl, kSdlDraw2DVertMslSize}, {kSdlDraw2DFragMsl, kSdlDraw2DFragMslSize}};
            }
            if (id == ShaderIds::lit3D) {
                return StageCodes{{kSdlLit3DVertMsl, kSdlLit3DVertMslSize}, {kSdlLit3DFragMsl, kSdlLit3DFragMslSize}};
            }
            if (id == ShaderIds::lit3DShadowed) {
                return StageCodes{{kSdlLit3DShadowedVertMsl, kSdlLit3DShadowedVertMslSize}, {kSdlLit3DShadowedFragMsl, kSdlLit3DShadowedFragMslSize}};
            }
            if (id == ShaderIds::shadowDepth3D) {
                return StageCodes{{kSdlShadowDepth3DVertMsl, kSdlShadowDepth3DVertMslSize}, {kSdlEmptyFragMsl, kSdlEmptyFragMslSize}};
            }
            if (id == ShaderIds::lit3DInstanced) {
                return StageCodes{{kSdlLit3DInstancedVertMsl, kSdlLit3DInstancedVertMslSize}, {kSdlLit3DInstancedFragMsl, kSdlLit3DInstancedFragMslSize}};
            }
            if (id == ShaderIds::lit3DShadowedInstanced) {
                return StageCodes{{kSdlLit3DShadowedInstancedVertMsl, kSdlLit3DShadowedInstancedVertMslSize}, {kSdlLit3DShadowedInstancedFragMsl, kSdlLit3DShadowedInstancedFragMslSize}};
            }
            if (id == ShaderIds::lit3DSurfaceInstanced) {
                return StageCodes{{kSdlLit3DSurfaceInstancedVertMsl, kSdlLit3DSurfaceInstancedVertMslSize}, {kSdlLit3DSurfaceInstancedFragMsl, kSdlLit3DSurfaceInstancedFragMslSize}};
            }
            if (id == ShaderIds::lit3DSurfaceShadowedInstanced) {
                return StageCodes{{kSdlLit3DSurfaceShadowedInstancedVertMsl, kSdlLit3DSurfaceShadowedInstancedVertMslSize},
                                  {kSdlLit3DSurfaceShadowedInstancedFragMsl, kSdlLit3DSurfaceShadowedInstancedFragMslSize}};
            }
            if (id == ShaderIds::lit3DSkinned) {
                return StageCodes{{kSdlLit3DSkinnedVertMsl, kSdlLit3DSkinnedVertMslSize}, {kSdlLit3DSkinnedFragMsl, kSdlLit3DSkinnedFragMslSize}};
            }
            if (id == ShaderIds::shadowDepth3DInstanced) {
                return StageCodes{{kSdlShadowDepth3DInstancedVertMsl, kSdlShadowDepth3DInstancedVertMslSize}, {kSdlEmptyFragMsl, kSdlEmptyFragMslSize}};
            }
            if (id == ShaderIds::lit3DSkinnedShadowed) {
                return StageCodes{{kSdlLit3DSkinnedShadowedVertMsl, kSdlLit3DSkinnedShadowedVertMslSize}, {kSdlLit3DSkinnedShadowedFragMsl, kSdlLit3DSkinnedShadowedFragMslSize}};
            }
            if (id == ShaderIds::shadowDepth3DSkinned) {
                return StageCodes{{kSdlShadowDepth3DSkinnedVertMsl, kSdlShadowDepth3DSkinnedVertMslSize}, {kSdlEmptyFragMsl, kSdlEmptyFragMslSize}};
            }
            return {};
        }
#else
        Optional<StageCodes> FindMetal(ShaderId /*id*/) {
            return {};
        }
#endif

        // SDL counts the slots from 0, so a shader with a Draw block has the Frame slot below it, declared or not
        uint32_t CountUniformSlots(const ShaderInterface& declared) {
            if (declared.drawConstantsSize != 0) {
                return static_cast<uint32_t>(ConstantsSlot::Draw) + 1;
            }
            return declared.frameConstantsSize != 0 ? static_cast<uint32_t>(ConstantsSlot::Frame) + 1 : 0;
        }

    }  // namespace

    Optional<SdlGpuShader> FindSdlGpuShader(ShaderId id, SdlGpuDriver driver) {
        const bool metal = driver == SdlGpuDriver::Metal;
        const Optional<ShaderInterface> declared = FindShaderInterface(id);
        const Optional<StageCodes> codes = metal ? FindMetal(id) : FindSpirv(id);
        if (!declared || !codes) {
            return {};
        }
        const uint32_t uniforms = CountUniformSlots(*declared);
        SdlGpuShader shader;
        shader.declared = *declared;
        shader.vertex = {codes->vertex, metal ? kMetalVertexEntryPoint : kSpirvEntryPoint, 0, uniforms, declared->storageStride != 0 ? 1u : 0u};
        shader.fragment = {codes->fragment, metal ? kMetalFragmentEntryPoint : kSpirvEntryPoint};
        if (declared->fragmentStage) {
            shader.fragment.samplers = declared->textureSlots;
            shader.fragment.uniformBuffers = uniforms;
        }
        return shader;
    }

    uint32_t SdlGpuShaderFormatOf(SdlGpuDriver driver) {
        return driver == SdlGpuDriver::Metal ? SDL_GPU_SHADERFORMAT_MSL : SDL_GPU_SHADERFORMAT_SPIRV;
    }

    SDL_GPUShader* CreateSdlGpuShader(SDL_GPUDevice& device, SdlGpuDriver driver, SdlGpuShaderStage stage, const SdlGpuShaderCode& code) {
        SDL_GPUShaderCreateInfo info{};
        info.code = code.code.data();
        info.code_size = code.code.size();
        info.entrypoint = code.entryPoint;
        info.format = SdlGpuShaderFormatOf(driver);
        info.stage = stage == SdlGpuShaderStage::Vertex ? SDL_GPU_SHADERSTAGE_VERTEX : SDL_GPU_SHADERSTAGE_FRAGMENT;
        info.num_samplers = code.samplers;
        info.num_uniform_buffers = code.uniformBuffers;
        info.num_storage_buffers = code.storageBuffers;
        return SDL_CreateGPUShader(&device, &info);
    }

}  // namespace BECore
