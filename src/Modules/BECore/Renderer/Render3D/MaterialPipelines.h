#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Renderer/Gpu/IGpuDevice.h>
#include <BECore/Renderer/Render3D/ShaderInterface.h>
#include <BECore/Types/Types.h>
#include <cstdint>

namespace BECore {

    class MaterialResource;

    /// The textures of a material's shader that are not the material's to fill
    struct ShadowTextureNames {
        static constexpr auto shadowMap = "shadowMap"_intern;
    };

    /// As ShadowTextureNames: the radiance of the scene's environment, white without one
    struct EnvironmentTextureNames {
        static constexpr auto environmentMap = "environmentMap"_intern;
    };

    /// The same for the frame's ambient occlusion: a shader of a material takes it by declaring a texture of this name
    struct AmbientOcclusionTextureNames {
        static constexpr auto ambientOcclusionMap = "ambientOcclusionMap"_intern;
    };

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
     * that it is tried, and logged, once, until a shader of the library is replaced.
     */
    class MaterialPipelines {
    public:
        /**
         * @brief The pipeline of the material's shader for a static or a skinned mesh
         *
         * Without a `pipeline` the surface shaders draw the batch: the family has no member for such a mesh, or the member does not fit. In a
         * @p shadowed pass whose shadow is @p cascaded, a member that reads `shadowMap` but does not declare LitFrameConstants up to the
         * cascades at least is passed over, so the unshadowed one draws.
         */
        [[nodiscard]] LitBinding FindOwnShader(IGpuDevice& device, const MaterialResource& material, bool skinned, bool shadowed, bool cascaded, bool doubleSided, ColorFormat format);

        /**
         * @brief The surface pipeline @p desc (the lit variant @p variant) in the state of @p material
         *
         * Null when the renderer's own pipeline serves: the state is what @p desc has already, or the device refused it. The pipeline has the
         * colour format of @p desc.
         */
        [[nodiscard]] IGpuPipeline* FindSurface(IGpuDevice& device, const MaterialResource& material, PipelineDesc desc, size_t variant, bool shadowed, bool doubleSided);

        void Clear() {
            _entries.clear();
        }

        /**
         * @brief Call once for a move of `ShaderLibrary::GetRevision()` from @p seenRevision: the pipelines of replaced shaders are made anew
         *
         * One the device refuses stays as it is. What could not be made is forgotten, and so is a pipeline whose shader has another draw block
         * now: the next FindOwnShader() or FindSurface() makes them.
         */
        void FollowShaderReplacements(IGpuDevice& device, uint64_t seenRevision);

        /// The description a material's shader of the name @p id is held to, by the member of a family its suffix says it is; the draw block is
        /// the material's own and the size here is 0. @p declaredFrameSize, the shader's own, is taken when it is the Frame block without the
        /// local lights (FrameConstants, in a shadowed member ShadowedFrameConstants): the pipeline is given the front of the block it reads
        [[nodiscard]] static PipelineDesc MakeMemberDesc(ShaderId id, uint32_t declaredFrameSize = 0);

    private:
        /// What a pipeline is made of; an empty shader is a surface pipeline in another state
        struct Key {
            PoolString shader;
            size_t variant = 0;  ///< of a surface pipeline the lit variant, of a material's shader whether the mesh is skinned
            bool shadowed = false;
            bool cascaded = false;                     ///< of a material's shader in a shadowed pass: the shadow has cascades
            ColorFormat format = ColorFormat::Output;  ///< of the pass the pipeline is bound in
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
        /// An entry without a pipeline when the family has no member for @p key or the member cannot draw; @p otherwise ends the log line of why
        [[nodiscard]] static Entry MakeOwnShader(IGpuDevice& device, const Key& key, StringView otherwise);
        /// Leaves @p entry without a pipeline when it is to be forgotten
        static void RemakeOwnShader(IGpuDevice& device, Entry& entry, uint64_t seenRevision);

        Vector<Entry> _entries;
    };

}  // namespace BECore
