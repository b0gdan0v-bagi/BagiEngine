#include "SdlGpuShaderTable.h"

#include <BECore/GameManager/CoreManager.h>
#include <BECore/Renderer/Shader/ShaderLibrary.h>
#include <SDL3/SDL_gpu.h>

namespace BECore {

    namespace {

        constexpr const char* kSpirvEntryPoint = "main";
        constexpr const char* kMetalVertexEntryPoint = "vsMain";
        constexpr const char* kMetalFragmentEntryPoint = "fsMain";

        /// The shader a depth-only pipeline takes its fragment stage from: SDL refuses a pipeline without one
        struct Names {
            static constexpr auto emptyFragment = "EmptyFragment"_intern;
        };

        // SDL counts the slots from 0, so a shader with a Draw block has the Frame slot below it, declared or not
        uint32_t CountUniformSlots(const ShaderInterface& declared) {
            if (declared.drawConstantsSize != 0) {
                return static_cast<uint32_t>(ConstantsSlot::Draw) + 1;
            }
            return declared.frameConstantsSize != 0 ? static_cast<uint32_t>(ConstantsSlot::Frame) + 1 : 0;
        }

    }  // namespace

    Optional<SdlGpuShaderCode> FindSdlGpuStage(ShaderId id, SdlGpuDriver driver, SdlGpuShaderStage stage) {
        const bool metal = driver == SdlGpuDriver::Metal;
        const CompiledShader* shader = CoreManager::GetShaderLibrary().Resolve(id);
        if (shader == nullptr) {
            return {};
        }
        const bool vertex = stage == SdlGpuShaderStage::Vertex;
        const Vector<uint8_t>* blob = shader->blobs.Find(metal ? ShaderForm::Metal : ShaderForm::SdlSpirv, vertex ? ShaderStage::Vertex : ShaderStage::Fragment);
        if (blob == nullptr || blob->empty()) {
            return {};
        }
        const char* entryPoint = kSpirvEntryPoint;
        if (metal) {
            entryPoint = vertex ? kMetalVertexEntryPoint : kMetalFragmentEntryPoint;
        }
        return SdlGpuShaderCode{.code = {blob->data(), blob->size()}, .entryPoint = entryPoint};
    }

    Optional<SdlGpuShader> FindSdlGpuShader(ShaderId id, SdlGpuDriver driver) {
        const Optional<ShaderInterface> declared = FindShaderInterface(id);
        const Optional<SdlGpuShaderCode> vertex = declared ? FindSdlGpuStage(id, driver, SdlGpuShaderStage::Vertex) : Optional<SdlGpuShaderCode>{};
        const Optional<SdlGpuShaderCode> fragment =
            vertex ? FindSdlGpuStage(declared->fragmentStage ? id : ShaderId(Names::emptyFragment), driver, SdlGpuShaderStage::Fragment) : Optional<SdlGpuShaderCode>{};
        if (!fragment) {
            return {};
        }
        const uint32_t uniforms = CountUniformSlots(*declared);
        SdlGpuShader shader{.declared = *declared, .vertex = *vertex, .fragment = *fragment};
        shader.vertex.uniformBuffers = uniforms;
        shader.vertex.storageBuffers = declared->storageStride != 0 ? 1u : 0u;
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
