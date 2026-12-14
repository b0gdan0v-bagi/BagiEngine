#include "SpritePipelines.h"

#include <BECore/GameManager/CoreManager.h>
#include <BECore/Logger/LogEvent.h>
#include <BECore/Renderer/Gpu/GpuPainter2D.h>
#include <BECore/Renderer/Shader/ShaderLibrary.h>

namespace BECore {

    const SpritePipelines::Entry* SpritePipelines::Find(IGpuDevice& device, const Key& key) {
        auto entry = std::ranges::find(_entries, key, &Entry::key);
        if (entry == _entries.end()) {
            _entries.push_back(Make(device, key, "its sprites are drawn without the material"));
            entry = _entries.end() - 1;
        }
        return entry->pipeline ? &*entry : nullptr;
    }

    SpritePipelines::Entry SpritePipelines::Make(IGpuDevice& device, const Key& key, StringView otherwise) {
        Entry entry{key};
        const CompiledShader* const compiled = CoreManager::GetShaderLibrary().Resolve(key.shader);
        if (compiled == nullptr) {
            return entry;  // the library has said why
        }
        std::expected<IntrusivePtr<IGpuPipeline>, String> made = device.CreatePipeline(GpuPainter2D::MakeSpritePipelineDesc(key.shader, key.blend, key.drawConstantsSize));
        if (!made) {
            LOG_ERROR("GpuPainter2D: the pipeline of the sprite shader {} was refused, {}: {}", key.shader.ToStringView(), otherwise, made.error());
            return entry;
        }
        entry.pipeline = std::move(*made);
        const Vector<String>& names = compiled->reflection.textureNames;
        entry.textureCount = static_cast<uint32_t>(std::min(names.size(), entry.textureNames.size()));
        for (uint32_t slot = 0; slot < entry.textureCount; ++slot) {
            entry.textureNames[slot] = PoolString::Intern(names[slot]);
        }
        return entry;
    }

    void SpritePipelines::FollowShaderReplacements(IGpuDevice& device, uint64_t seenRevision) {
        const ShaderLibrary& library = CoreManager::GetShaderLibrary();
        for (Entry& entry : _entries) {
            if (!entry.pipeline || library.GetRevision(entry.key.shader) <= seenRevision) {
                continue;
            }
            // A material with a block of another size asks under another key, so this one has no user left
            const CompiledShader* const current = library.Find(entry.key.shader);
            if (current != nullptr && current->reflection.drawConstantsSize != entry.key.drawConstantsSize) {
                entry.pipeline = {};
                continue;
            }
            Entry made = Make(device, entry.key, "the one before stays");
            if (made.pipeline) {
                entry = std::move(made);
            }
        }
        eastl::erase_if(_entries, [](const Entry& entry) { return !entry.pipeline; });
    }

}  // namespace BECore
