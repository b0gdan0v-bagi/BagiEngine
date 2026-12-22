#pragma once

#include <BECore/Types/Types.h>
#include <webgpu/webgpu.h>

namespace BECore {

    template <auto Release>
    struct WebGpuReleaser {
        void operator()(auto* handle) const {
            Release(handle);
        }
    };

    // A texture's memory goes at once, not when the last reference to it does: commands already submitted still read it
    struct WebGpuTextureDestroyer {
        void operator()(WGPUTexture texture) const {
            wgpuTextureDestroy(texture);
            wgpuTextureRelease(texture);
        }
    };

    // For a buffer that nothing outside its owner holds: its memory goes at once
    struct WebGpuBufferDestroyer {
        void operator()(WGPUBuffer buffer) const {
            wgpuBufferDestroy(buffer);
            wgpuBufferRelease(buffer);
        }
    };

    using WebGpuBindGroupLayoutPtr = UniquePtr<WGPUBindGroupLayoutImpl, WebGpuReleaser<&wgpuBindGroupLayoutRelease>>;
    using WebGpuBindGroupPtr = UniquePtr<WGPUBindGroupImpl, WebGpuReleaser<&wgpuBindGroupRelease>>;
    using WebGpuBufferPtr = UniquePtr<WGPUBufferImpl, WebGpuReleaser<&wgpuBufferRelease>>;
    using WebGpuCommandBufferPtr = UniquePtr<WGPUCommandBufferImpl, WebGpuReleaser<&wgpuCommandBufferRelease>>;
    using WebGpuCommandEncoderPtr = UniquePtr<WGPUCommandEncoderImpl, WebGpuReleaser<&wgpuCommandEncoderRelease>>;
    using WebGpuDevicePtr = UniquePtr<WGPUDeviceImpl, WebGpuReleaser<&wgpuDeviceRelease>>;
    using WebGpuInstancePtr = UniquePtr<WGPUInstanceImpl, WebGpuReleaser<&wgpuInstanceRelease>>;
    using WebGpuOwnBufferPtr = UniquePtr<WGPUBufferImpl, WebGpuBufferDestroyer>;
    using WebGpuPipelineLayoutPtr = UniquePtr<WGPUPipelineLayoutImpl, WebGpuReleaser<&wgpuPipelineLayoutRelease>>;
    using WebGpuQuerySetPtr = UniquePtr<WGPUQuerySetImpl, WebGpuReleaser<&wgpuQuerySetRelease>>;
    using WebGpuQueuePtr = UniquePtr<WGPUQueueImpl, WebGpuReleaser<&wgpuQueueRelease>>;
    using WebGpuRenderPassPtr = UniquePtr<WGPURenderPassEncoderImpl, WebGpuReleaser<&wgpuRenderPassEncoderRelease>>;
    using WebGpuRenderPipelinePtr = UniquePtr<WGPURenderPipelineImpl, WebGpuReleaser<&wgpuRenderPipelineRelease>>;
    using WebGpuSamplerPtr = UniquePtr<WGPUSamplerImpl, WebGpuReleaser<&wgpuSamplerRelease>>;
    using WebGpuShaderModulePtr = UniquePtr<WGPUShaderModuleImpl, WebGpuReleaser<&wgpuShaderModuleRelease>>;
    using WebGpuSurfacePtr = UniquePtr<WGPUSurfaceImpl, WebGpuReleaser<&wgpuSurfaceRelease>>;
    using WebGpuTexturePtr = UniquePtr<WGPUTextureImpl, WebGpuTextureDestroyer>;
    using WebGpuTextureViewPtr = UniquePtr<WGPUTextureViewImpl, WebGpuReleaser<&wgpuTextureViewRelease>>;

    /// @p text as the API takes it: not copied, so it lives as long as the call
    [[nodiscard]] inline WGPUStringView ToWebGpu(StringView text) {
        return WGPUStringView{text.data(), text.size()};
    }

    [[nodiscard]] inline String FromWebGpu(WGPUStringView text) {
        if (!text.data) {
            return {};
        }
        return text.length == WGPU_STRLEN ? String(text.data) : String(text.data, text.length);
    }

}  // namespace BECore
