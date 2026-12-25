#include "WebGpuBindings.h"

namespace BECore {

    namespace {

        constexpr uint32_t kFrameBinding = 0;
        constexpr uint32_t kStorageBinding = 1;
        constexpr uint32_t kDrawBinding = 2;
        constexpr uint32_t kGroupZeroBindings = 3;
        constexpr uint32_t kBindingsPerSlot = 2;  // the texture and its sampler
        // How long a group of textures that no draw asks for is kept
        constexpr uint64_t kKeptFrames = 60;
        // What a key gives each of its parts: the sizes of two blocks, the numbers of three pages
        constexpr uint32_t kKeyPartBits = 16;
        // Where a part of the key of a group of textures carries the slot's sampling: bits that no serial of an image reaches
        constexpr uint32_t kKeySamplingShift = 56;
        static_assert(kTextureSamplingCount <= (1u << (64 - kKeySamplingShift)));

        WGPUAddressMode ToAddressMode(TextureWrap wrap) {
            switch (wrap) {
                case TextureWrap::Clamp:
                    return WGPUAddressMode_ClampToEdge;
                case TextureWrap::Repeat:
                    return WGPUAddressMode_Repeat;
                case TextureWrap::Mirror:
                    return WGPUAddressMode_MirrorRepeat;
            }
            return WGPUAddressMode_ClampToEdge;
        }

        uint32_t TextureLayoutKey(uint32_t count, uint32_t depthSlots) {
            return count | (depthSlots << kKeyPartBits);
        }

        uint64_t BlockSizesKey(uint32_t frameSize, uint32_t drawSize) {
            return uint64_t{frameSize} | (uint64_t{drawSize} << kKeyPartBits);
        }

        uint64_t LayoutKey(uint32_t frameSize, uint32_t drawSize, bool storage) {
            return BlockSizesKey(frameSize, drawSize) | (uint64_t{storage} << (2 * kKeyPartBits));
        }

    }  // namespace

    void WebGpuBindings::Initialize(WGPUDevice device) {
        _device = device;
        const WGPUSamplerDescriptor nearest = WGPU_SAMPLER_DESCRIPTOR_INIT;
        _depthSampler.reset(wgpuDeviceCreateSampler(device, &nearest));
    }

    void WebGpuBindings::Destroy() {
        _textureGroups.clear();
        _constantsGroups.clear();
        _constantsLayouts.clear();
        _textureLayouts.clear();
        for (WebGpuSamplerPtr& sampler : _samplers) {
            sampler.reset();
        }
        _depthSampler.reset();
        _device = nullptr;
    }

    void WebGpuBindings::BeginFrame() {
        ++_frame;
        for (auto group = _textureGroups.begin(); group != _textureGroups.end();) {
            group = _frame - group->second.usedIn > kKeptFrames ? _textureGroups.erase(group) : eastl::next(group);
        }
    }

    WGPUBindGroupLayout WebGpuBindings::GetConstantsLayout(uint32_t frameSize, uint32_t drawSize, bool storage) {
        WebGpuBindGroupLayoutPtr& layout = _constantsLayouts[LayoutKey(frameSize, drawSize, storage)];
        if (!layout) {
            Array<WGPUBindGroupLayoutEntry, kGroupZeroBindings> entries{};
            size_t count = 0;
            const auto add = [&entries, &count](uint32_t binding, WGPUShaderStage visibility, WGPUBufferBindingType type, uint32_t minSize) {
                WGPUBindGroupLayoutEntry entry = WGPU_BIND_GROUP_LAYOUT_ENTRY_INIT;
                entry.binding = binding;
                entry.visibility = visibility;
                entry.buffer.type = type;
                entry.buffer.hasDynamicOffset = 1;
                entry.buffer.minBindingSize = minSize;
                entries[count++] = entry;
            };
            constexpr WGPUShaderStage kBothStages = WGPUShaderStage_Vertex | WGPUShaderStage_Fragment;
            if (frameSize != 0) {
                add(kFrameBinding, kBothStages, WGPUBufferBindingType_Uniform, frameSize);
            }
            if (storage) {
                add(kStorageBinding, WGPUShaderStage_Vertex, WGPUBufferBindingType_ReadOnlyStorage, 0);
            }
            if (drawSize != 0) {
                add(kDrawBinding, kBothStages, WGPUBufferBindingType_Uniform, drawSize);
            }
            WGPUBindGroupLayoutDescriptor descriptor = WGPU_BIND_GROUP_LAYOUT_DESCRIPTOR_INIT;
            descriptor.entryCount = count;
            descriptor.entries = entries.data();
            layout.reset(wgpuDeviceCreateBindGroupLayout(_device, &descriptor));
        }
        return layout.get();
    }

    WGPUBindGroupLayout WebGpuBindings::GetTextureLayout(uint32_t count, uint32_t depthSlots) {
        ASSERT(count > 0 && count <= kMaxTextureSlots);
        WebGpuBindGroupLayoutPtr& layout = _textureLayouts[TextureLayoutKey(count, depthSlots)];
        if (!layout) {
            Array<WGPUBindGroupLayoutEntry, kMaxTextureSlots * kBindingsPerSlot> entries{};
            for (uint32_t slot = 0; slot < count; ++slot) {
                WGPUBindGroupLayoutEntry texture = WGPU_BIND_GROUP_LAYOUT_ENTRY_INIT;
                texture.binding = slot * kBindingsPerSlot;
                texture.visibility = WGPUShaderStage_Fragment;
                const bool depth = (depthSlots & (1u << slot)) != 0;
                texture.texture.sampleType = depth ? WGPUTextureSampleType_UnfilterableFloat : WGPUTextureSampleType_Float;
                texture.texture.viewDimension = WGPUTextureViewDimension_2D;
                WGPUBindGroupLayoutEntry sampler = WGPU_BIND_GROUP_LAYOUT_ENTRY_INIT;
                sampler.binding = slot * kBindingsPerSlot + 1;
                sampler.visibility = WGPUShaderStage_Fragment;
                sampler.sampler.type = depth ? WGPUSamplerBindingType_NonFiltering : WGPUSamplerBindingType_Filtering;
                entries[slot * kBindingsPerSlot] = texture;
                entries[slot * kBindingsPerSlot + 1] = sampler;
            }
            WGPUBindGroupLayoutDescriptor descriptor = WGPU_BIND_GROUP_LAYOUT_DESCRIPTOR_INIT;
            descriptor.entryCount = static_cast<size_t>(count) * kBindingsPerSlot;
            descriptor.entries = entries.data();
            layout.reset(wgpuDeviceCreateBindGroupLayout(_device, &descriptor));
        }
        return layout.get();
    }

    WGPUBindGroup WebGpuBindings::FindConstantsGroup(uint32_t frameSize, uint32_t drawSize, uint64_t storageSize, const WebGpuRingRange& frame, const WebGpuRingRange& draw,
                                                     const WebGpuRingRange& storage) {
        const uint64_t framePage = frameSize != 0 ? frame.page : 0;
        const uint64_t drawPage = drawSize != 0 ? draw.page : 0;
        const uint64_t storagePage = storageSize != 0 ? storage.page : 0;
        const ConstantsKey key{BlockSizesKey(frameSize, drawSize), storageSize, framePage | (drawPage << kKeyPartBits) | (storagePage << (2 * kKeyPartBits))};
        WebGpuBindGroupPtr& group = _constantsGroups[key];
        if (!group) {
            Array<WGPUBindGroupEntry, kGroupZeroBindings> entries{};
            size_t count = 0;
            const auto add = [&entries, &count](uint32_t binding, uint64_t size, const WebGpuRingRange& range) {
                if (size == 0) {
                    return;
                }
                WGPUBindGroupEntry entry = WGPU_BIND_GROUP_ENTRY_INIT;
                entry.binding = binding;
                entry.buffer = range.buffer;
                entry.size = size;
                entries[count++] = entry;
            };
            add(kFrameBinding, frameSize, frame);
            add(kStorageBinding, storageSize, storage);
            add(kDrawBinding, drawSize, draw);
            WGPUBindGroupDescriptor descriptor = WGPU_BIND_GROUP_DESCRIPTOR_INIT;
            descriptor.layout = GetConstantsLayout(frameSize, drawSize, storageSize != 0);
            descriptor.entryCount = count;
            descriptor.entries = entries.data();
            group.reset(wgpuDeviceCreateBindGroup(_device, &descriptor));
        }
        return group.get();
    }

    WGPUSampler WebGpuBindings::FindSampler(const TextureSampling& sampling) {
        WebGpuSamplerPtr& sampler = _samplers[TextureSamplingIndex(sampling)];
        if (!sampler) {
            WGPUSamplerDescriptor descriptor = WGPU_SAMPLER_DESCRIPTOR_INIT;
            descriptor.addressModeU = ToAddressMode(sampling.wrap.u);
            descriptor.addressModeV = ToAddressMode(sampling.wrap.v);
            descriptor.addressModeW = WGPUAddressMode_ClampToEdge;
            descriptor.magFilter = WGPUFilterMode_Linear;
            descriptor.minFilter = WGPUFilterMode_Linear;
            descriptor.mipmapFilter = WGPUMipmapFilterMode_Linear;
            descriptor.maxAnisotropy = static_cast<uint16_t>(sampling.anisotropy);
            sampler.reset(wgpuDeviceCreateSampler(_device, &descriptor));
        }
        return sampler.get();
    }

    WGPUBindGroup WebGpuBindings::FindTextureGroup(const Textures& textures) {
        // The default sampling adds nothing: its index is 0
        Array<uint64_t, kMaxTextureSlots> key = textures.serials;
        for (uint32_t slot = 0; slot < textures.count; ++slot) {
            key[slot] |= uint64_t{TextureSamplingIndex(textures.samplings[slot])} << kKeySamplingShift;
        }
        TextureGroup& found = _textureGroups[key];
        found.usedIn = _frame;
        if (!found.group) {
            Array<WGPUBindGroupEntry, kMaxTextureSlots * kBindingsPerSlot> entries{};
            for (uint32_t slot = 0; slot < textures.count; ++slot) {
                WGPUBindGroupEntry texture = WGPU_BIND_GROUP_ENTRY_INIT;
                texture.binding = slot * kBindingsPerSlot;
                texture.textureView = textures.views[slot];
                WGPUBindGroupEntry sampler = WGPU_BIND_GROUP_ENTRY_INIT;
                sampler.binding = slot * kBindingsPerSlot + 1;
                sampler.sampler = (textures.depthSlots & (1u << slot)) != 0 ? _depthSampler.get() : FindSampler(textures.samplings[slot]);
                entries[slot * kBindingsPerSlot] = texture;
                entries[slot * kBindingsPerSlot + 1] = sampler;
            }
            WGPUBindGroupDescriptor descriptor = WGPU_BIND_GROUP_DESCRIPTOR_INIT;
            descriptor.layout = GetTextureLayout(textures.count, textures.depthSlots);
            descriptor.entryCount = static_cast<size_t>(textures.count) * kBindingsPerSlot;
            descriptor.entries = entries.data();
            found.group.reset(wgpuDeviceCreateBindGroup(_device, &descriptor));
        }
        return found.group.get();
    }

}  // namespace BECore
