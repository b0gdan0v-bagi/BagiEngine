#include "SdlGpuRenderTarget.h"

#include <BECore/Logger/LogEvent.h>
#include <BECore/Memory/MemTag.h>
#include <CoreSdlGpu/SdlGpuFormats.h>
#include <SDL3/SDL_gpu.h>

namespace BECore {

    namespace {

        // A floating ImGui window samples a target whether a frame has drawn into it or not (a minimized main window draws nothing), so the
        // texture gets a content as it is made. False when SDL gave the GPU nothing
        bool ClearNewTarget(SDL_GPUDevice& device, SDL_GPUTexture& texture) {
            BE_MEM_TAG(Driver);
            SDL_GPUCommandBuffer* commands = SDL_AcquireGPUCommandBuffer(&device);
            if (!commands) {
                return false;
            }
            SDL_GPUColorTargetInfo target{};
            target.texture = &texture;
            target.clear_color = SDL_FColor{0.0f, 0.0f, 0.0f, 1.0f};
            target.load_op = SDL_GPU_LOADOP_CLEAR;
            target.store_op = SDL_GPU_STOREOP_STORE;
            SDL_GPURenderPass* pass = SDL_BeginGPURenderPass(commands, &target, 1, nullptr);
            if (pass) {
                SDL_EndGPURenderPass(pass);
            }
            return SDL_SubmitGPUCommandBuffer(commands) && pass;
        }

    }  // namespace

    IntrusivePtr<SdlGpuRenderTarget> SdlGpuRenderTarget::Create(SDL_GPUDevice& device, SdlGpuObjects& objects, uint32_t width, uint32_t height, ColorFormat format) {
        BE_PROFILE_SCOPE("SdlGpuRenderTarget::Create");
        if (width == 0 || height == 0 || width > kSdlGpuMaxTextureSide || height > kSdlGpuMaxTextureSide) {
            LOG_ERROR("SDL GPU: the device makes no render target of {} x {}", width, height);
            return {};
        }
        SDL_GPUTextureCreateInfo info{};
        info.type = SDL_GPU_TEXTURETYPE_2D;
        info.format = ToSdlGpuColorFormat(format);
        // Sampled by ImGui::Image, and by a later pass of the device (SetTargetTexture())
        info.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER;
        info.width = width;
        info.height = height;
        info.layer_count_or_depth = 1;
        info.num_levels = 1;
        info.sample_count = SDL_GPU_SAMPLECOUNT_1;
        SdlGpuHandles handles;
        handles.texture = SDL_CreateGPUTexture(&device, &info);
        if (!handles.texture) {
            LOG_ERROR("SDL GPU: a render target of {} x {} could not be made: {}", width, height, SDL_GetError());
            return {};
        }
        if (!ClearNewTarget(device, *handles.texture)) {
            LOG_ERROR("SDL GPU: a render target of {} x {} could not be cleared: {}", width, height, SDL_GetError());
            SDL_ReleaseGPUTexture(&device, handles.texture);
            return {};
        }
        return New<SdlGpuRenderTarget>(width, height, format, objects, handles);
    }

}  // namespace BECore
