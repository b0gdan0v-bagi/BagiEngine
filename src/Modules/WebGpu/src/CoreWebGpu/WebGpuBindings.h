#pragma once

#include <BECore/Renderer/Gpu/GpuTypes.h>
#include <BECore/Types/Types.h>
#include <CoreWebGpu/WebGpuObjects.h>
#include <CoreWebGpu/WebGpuRing.h>
#include <cstddef>
#include <cstdint>

namespace BECore {

    /**
     * The bind group layouts and bind groups of one device, after the bindings a shader is compiled with (`ShaderBindings.slangh`,
     * BAGI_WGSL): group 0 holds the Frame block at binding 0 and the Draw block at binding 2, both at dynamic offsets into a ring; group 1
     * holds the texture of slot n at binding 2n and its sampler at 2n + 1.
     *
     * A depth texture is no filterable float, which the layout has to say and a shader declaration does not (`Sampler2D` for both): the layout of
     * group 1, and so the pipeline, follows which slots of a draw hold one. Such a slot has an unfiltering sampler.
     *
     * The layouts are made from what a shader declares, never taken from a pipeline (`layout: 'auto'`), so that pipelines of the same
     * declaration share their bind groups. A group of textures is made at the first draw that needs it and let go of once no draw has asked
     * for it for some frames: the key is the serial of each image, so a released texture is never taken for a new one.
     */
    class WebGpuBindings {
    public:
        /// The images of the slots of a draw: serial and view, from slot 0 without a gap
        struct Textures {
            Array<uint64_t, kMaxTextureSlots> serials{};
            Array<WGPUTextureView, kMaxTextureSlots> views{};
            uint32_t count = 0;
            uint32_t depthSlots = 0;  ///< a bit per slot that holds a depth texture
        };

        void Initialize(WGPUDevice device);
        void Destroy();

        /// A new frame: lets go of the groups of textures that no draw has asked for in a while
        void BeginFrame();

        /// The layout of group 0 for blocks of these sizes, 0 for no block; empty of bindings with neither
        [[nodiscard]] WGPUBindGroupLayout GetConstantsLayout(uint32_t frameSize, uint32_t drawSize);
        /// The layout of group 1 for @p count texture slots, at least one, of which @p depthSlots (a bit per slot) hold depth textures
        [[nodiscard]] WGPUBindGroupLayout GetTextureLayout(uint32_t count, uint32_t depthSlots);

        /// The group 0 over the pages that @p frame and @p draw lie in; the range of an absent block is not read
        [[nodiscard]] WGPUBindGroup FindConstantsGroup(uint32_t frameSize, uint32_t drawSize, const WebGpuRingRange& frame, const WebGpuRingRange& draw);
        /// The group 1 of @p textures, at least one
        [[nodiscard]] WGPUBindGroup FindTextureGroup(const Textures& textures);

    private:
        struct SerialsHash {
            [[nodiscard]] size_t operator()(const Array<uint64_t, kMaxTextureSlots>& serials) const;
        };

        struct TextureGroup {
            WebGpuBindGroupPtr group;
            uint64_t usedIn = 0;  // the frame
        };

        WGPUDevice _device = nullptr;
        WebGpuSamplerPtr _sampler;       // trilinear, clamped to the edge
        WebGpuSamplerPtr _depthSampler;  // nearest, clamped to the edge
        HashMap<uint32_t, WebGpuBindGroupLayoutPtr> _textureLayouts;
        HashMap<uint64_t, WebGpuBindGroupLayoutPtr> _constantsLayouts;
        HashMap<uint64_t, WebGpuBindGroupPtr> _constantsGroups;
        HashMap<Array<uint64_t, kMaxTextureSlots>, TextureGroup, SerialsHash> _textureGroups;
        uint64_t _frame = 0;
    };

}  // namespace BECore
