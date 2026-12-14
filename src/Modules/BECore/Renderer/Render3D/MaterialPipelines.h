#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Renderer/Gpu/IGpuDevice.h>
#include <BECore/Renderer/Render3D/ShaderInterface.h>
#include <BECore/Types/Types.h>
#include <cstdint>

namespace BECore {

    class MaterialResource;

    /// What the lit pass binds for one batch besides its mesh and instances
    struct LitBinding {
        IGpuPipeline* pipeline = nullptr;
        /// The textures of a material's own shader by slot, bound by these names
        Array<PoolString, kMaxShaderTextureSlots> textureNames{};
        uint32_t textureCount = 0;
        bool ownShader = false;  ///< false: a surface pipeline of the engine, bound as that always is
    };

    /**
     * @brief The lit pipelines materials ask for, made at their first use and kept by shader, variant and state for one device
     *
     * A shader of a material is a family by name (`Renderer/Material/CLAUDE.md`, "A surface shader"). What could not be made is remembered, so
     * that it is tried, and logged, once.
     */
    class MaterialPipelines {
    public:
        /**
         * @brief The pipeline of the material's shader for a static or a skinned mesh
         *
         * Without a `pipeline` the surface shaders draw the batch: the family has no member for such a mesh, or the member does not fit.
         */
        [[nodiscard]] LitBinding FindOwnShader(IGpuDevice& device, const MaterialResource& material, bool skinned, bool shadowed, bool doubleSided);

        /**
         * @brief The surface pipeline @p desc (the lit variant @p variant) in the state of @p material
         *
         * Null when the renderer's own pipeline serves: the state is what @p desc has already, or the device refused it.
         */
        [[nodiscard]] IGpuPipeline* FindSurface(IGpuDevice& device, const MaterialResource& material, PipelineDesc desc, size_t variant, bool shadowed, bool doubleSided);

        void Clear() {
            _entries.clear();
        }

        /// The description a material's shader of the name @p id is held to, by the member of a family its suffix says it is; the draw block is
        /// the material's own and the size here is 0
        [[nodiscard]] static PipelineDesc MakeMemberDesc(ShaderId id);

    private:
        /// What a pipeline is made of; an empty shader is a surface pipeline in another state
        struct Key {
            PoolString shader;
            size_t variant = 0;  ///< of a surface pipeline the lit variant, of a material's shader whether the mesh is skinned
            bool shadowed = false;
            CullMode cull = CullMode::Back;
            BlendMode blend = BlendMode::Alpha;
            bool depthTest = true;
            bool depthWrite = true;
            uint32_t drawConstantsSize = 0;

            bool operator==(const Key&) const = default;
        };

        struct Entry {
            Key key;
            IntrusivePtr<IGpuPipeline> pipeline;  ///< null: refused, or the family has no such member
            Array<PoolString, kMaxShaderTextureSlots> textureNames{};
            uint32_t textureCount = 0;
        };

        [[nodiscard]] const Entry* Find(const Key& key) const;
        [[nodiscard]] static Entry MakeOwnShader(IGpuDevice& device, const Key& key);

        Vector<Entry> _entries;
    };

}  // namespace BECore
