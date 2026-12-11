#include "SdlGpuImGuiPipeline.h"

#include <CoreSdlGpu/SdlGpuShaderTable.h>
#include <imgui.h>

namespace BECore {

    namespace {

        constexpr uint32_t kVertexBufferSlot = 0;

        struct Names {
            static constexpr auto imGui = "ImGui"_intern;
        };

        // The vertex stage reads the block of the upstream backend, the fragment stage its texture
        Optional<SdlGpuShaderCode> StageCode(SdlGpuDriver driver, SdlGpuShaderStage stage) {
            Optional<SdlGpuShaderCode> code = FindSdlGpuStage(Names::imGui, driver, stage);
            if (code && stage == SdlGpuShaderStage::Vertex) {
                code->uniformBuffers = 1;
            } else if (code) {
                code->samplers = 1;
            }
            return code;
        }

        SDL_GPUGraphicsPipeline* CreatePipeline(SDL_GPUDevice& device, SDL_GPUTextureFormat format, SDL_GPUShader& vertex, SDL_GPUShader& fragment) {
            const SDL_GPUVertexBufferDescription buffer{kVertexBufferSlot, sizeof(ImDrawVert), SDL_GPU_VERTEXINPUTRATE_VERTEX, 0};
            const Array<SDL_GPUVertexAttribute, 3> attributes{{
                {0, kVertexBufferSlot, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2, offsetof(ImDrawVert, pos)},
                {1, kVertexBufferSlot, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2, offsetof(ImDrawVert, uv)},
                {2, kVertexBufferSlot, SDL_GPU_VERTEXELEMENTFORMAT_UBYTE4_NORM, offsetof(ImDrawVert, col)},
            }};

            SDL_GPUColorTargetDescription color{};
            color.format = format;
            color.blend_state.enable_blend = true;
            color.blend_state.color_blend_op = SDL_GPU_BLENDOP_ADD;
            color.blend_state.alpha_blend_op = SDL_GPU_BLENDOP_ADD;
            color.blend_state.src_color_blendfactor = SDL_GPU_BLENDFACTOR_SRC_ALPHA;
            color.blend_state.dst_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
            color.blend_state.src_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
            color.blend_state.dst_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;

            SDL_GPUGraphicsPipelineCreateInfo info{};
            info.vertex_shader = &vertex;
            info.fragment_shader = &fragment;
            info.vertex_input_state.vertex_buffer_descriptions = &buffer;
            info.vertex_input_state.num_vertex_buffers = 1;
            info.vertex_input_state.vertex_attributes = attributes.data();
            info.vertex_input_state.num_vertex_attributes = static_cast<Uint32>(attributes.size());
            info.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
            info.rasterizer_state.fill_mode = SDL_GPU_FILLMODE_FILL;
            info.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_NONE;
            info.target_info.color_target_descriptions = &color;
            info.target_info.num_color_targets = 1;
            return SDL_CreateGPUGraphicsPipeline(&device, &info);
        }

    }  // namespace

    SDL_GPUGraphicsPipeline* CreateSdlGpuImGuiPipeline(SDL_GPUDevice& device, SdlGpuDriver driver, SDL_GPUTextureFormat format) {
        BE_PROFILE_SCOPE("SdlGpu::CreateImGuiPipeline");
        const Optional<SdlGpuShaderCode> vertexCode = StageCode(driver, SdlGpuShaderStage::Vertex);
        const Optional<SdlGpuShaderCode> fragmentCode = StageCode(driver, SdlGpuShaderStage::Fragment);
        if (!vertexCode || !fragmentCode) {
            return nullptr;
        }
        SDL_GPUShader* vertex = CreateSdlGpuShader(device, driver, SdlGpuShaderStage::Vertex, *vertexCode);
        SDL_GPUShader* fragment = vertex ? CreateSdlGpuShader(device, driver, SdlGpuShaderStage::Fragment, *fragmentCode) : nullptr;
        SDL_GPUGraphicsPipeline* pipeline = fragment ? CreatePipeline(device, format, *vertex, *fragment) : nullptr;
        // The pipeline keeps what it needs of them
        if (vertex) {
            SDL_ReleaseGPUShader(&device, vertex);
        }
        if (fragment) {
            SDL_ReleaseGPUShader(&device, fragment);
        }
        return pipeline;
    }

}  // namespace BECore
