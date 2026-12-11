#include "VulkanShaderTable.h"

#include <BECore/GameManager/CoreManager.h>
#include <BECore/Renderer/Shader/ShaderLibrary.h>

namespace BECore {

    namespace {

        /// vkCreateShaderModule reads uint32_t words: the blob is whole words, and its address is aligned for them (a Vector's allocator gives
        /// more than that; the check keeps the code from reading what it does not own should that change)
        Optional<VulkanShaderStage> FindStage(const CompiledShader& shader, ShaderStage stage) {
            const Vector<uint8_t>* blob = shader.blobs.Find(ShaderForm::VulkanSpirv, stage);
            if (blob == nullptr || blob->empty() || blob->size() % sizeof(uint32_t) != 0 || reinterpret_cast<uintptr_t>(blob->data()) % alignof(uint32_t) != 0) {
                return {};
            }
            return VulkanShaderStage{.code = reinterpret_cast<const uint32_t*>(blob->data()), .sizeInBytes = static_cast<uint32_t>(blob->size())};
        }

    }  // namespace

    Optional<VulkanShaderInfo> FindVulkanShader(ShaderId id) {
        const CompiledShader* shader = CoreManager::GetShaderLibrary().Resolve(id);
        if (shader == nullptr) {
            return {};
        }
        const Optional<VulkanShaderStage> vertex = FindStage(*shader, ShaderStage::Vertex);
        if (!vertex) {
            return {};
        }
        VulkanShaderInfo info{.declared = shader->reflection.ToInterface(), .vertex = *vertex};
        if (info.declared.fragmentStage) {
            const Optional<VulkanShaderStage> fragment = FindStage(*shader, ShaderStage::Fragment);
            if (!fragment) {
                return {};
            }
            info.fragment = *fragment;
        }
        return info;
    }

}  // namespace BECore
