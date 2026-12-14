#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Renderer/BlendMode.h>
#include <BECore/Renderer/Gpu/GpuTypes.h>
#include <BECore/Renderer/Gpu/IGpuDevice.h>
#include <BECore/Renderer/Render3D/ShaderInterface.h>
#include <BECore/Types/Types.h>
#include <cstdint>

namespace BECore {

    /**
     * @brief The pipelines of the sprite materials of the 2D path, made at their first use and kept by shader, blend mode and draw block size for
     * one device
     *
     * What could not be made is remembered, so that it is tried, and logged, once, until a shader of the library is replaced.
     */
    class SpritePipelines {
    public:
        struct Key {
            ShaderId shader;
            BlendMode blend = BlendMode::Alpha;
            uint32_t drawConstantsSize = 0;

            bool operator==(const Key&) const = default;
        };

        struct Entry {
            Key key;
            IntrusivePtr<IGpuPipeline> pipeline;                       ///< null: refused
            Array<PoolString, kMaxShaderTextureSlots> textureNames{};  ///< what the shader calls its textures, by slot
            uint32_t textureCount = 0;
        };

        /// Null when the device has no pipeline of @p key. The entry lasts until the next call of this class
        [[nodiscard]] const Entry* Find(IGpuDevice& device, const Key& key);

        void Clear() {
            _entries.clear();
        }

        /**
         * @brief Call once for a move of `ShaderLibrary::GetRevision()` from @p seenRevision: the pipelines of replaced shaders are made anew
         *
         * One the device refuses stays as it is. What could not be made is forgotten, and so is a pipeline whose shader has another draw block
         * now: the next Find() makes them.
         */
        void FollowShaderReplacements(IGpuDevice& device, uint64_t seenRevision);

    private:
        /// An entry without a pipeline when it cannot be made; @p otherwise ends the log line of why
        [[nodiscard]] static Entry Make(IGpuDevice& device, const Key& key, StringView otherwise);

        Vector<Entry> _entries;
    };

}  // namespace BECore
