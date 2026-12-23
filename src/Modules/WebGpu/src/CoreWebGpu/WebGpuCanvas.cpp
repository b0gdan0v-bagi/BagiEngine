#include "WebGpuCanvas.h"

#include <BECore/Logger/LogEvent.h>

namespace BECore {

    namespace {

        constexpr uint32_t kPresentVertexCount = 3;

        // One triangle that covers the canvas. The canvas and the back buffer have one size and row 0 on top, so a fragment reads the texel
        // of its own position; the texel is decoded by the read and encoded by the sRGB view
        constexpr StringView kPresentShader = R"wgsl(
@group(0) @binding(0) var image: texture_2d<f32>;

@vertex
fn vertexMain(@builtin(vertex_index) index: u32) -> @builtin(position) vec4<f32> {
    let corner = vec2<f32>(f32((index << 1u) & 2u), f32(index & 2u));
    return vec4<f32>(corner * 2.0 - 1.0, 0.0, 1.0);
}

@fragment
fn fragmentMain(@builtin(position) position: vec4<f32>) -> @location(0) vec4<f32> {
    return vec4<f32>(textureLoad(image, vec2<i32>(position.xy), 0).rgb, 1.0);
}
)wgsl";

        WGPUTextureFormat SrgbViewOf(WGPUTextureFormat format) {
            switch (format) {
                case WGPUTextureFormat_BGRA8Unorm:
                    return WGPUTextureFormat_BGRA8UnormSrgb;
                case WGPUTextureFormat_RGBA8Unorm:
                    return WGPUTextureFormat_RGBA8UnormSrgb;
                default:
                    return WGPUTextureFormat_Undefined;
            }
        }

        WebGpuRenderPipelinePtr CreatePresentPipeline(WGPUDevice device, WGPUTextureFormat format) {
            WGPUShaderSourceWGSL source = WGPU_SHADER_SOURCE_WGSL_INIT;
            source.code = ToWebGpu(kPresentShader);
            WGPUShaderModuleDescriptor moduleDescriptor = WGPU_SHADER_MODULE_DESCRIPTOR_INIT;
            moduleDescriptor.nextInChain = &source.chain;
            const WebGpuShaderModulePtr module(wgpuDeviceCreateShaderModule(device, &moduleDescriptor));

            WGPUColorTargetState target = WGPU_COLOR_TARGET_STATE_INIT;
            target.format = format;
            WGPUFragmentState fragment = WGPU_FRAGMENT_STATE_INIT;
            fragment.module = module.get();
            fragment.entryPoint = ToWebGpu("fragmentMain");
            fragment.targetCount = 1;
            fragment.targets = &target;
            // No layout: the one texture of the shader is all the pass binds
            WGPURenderPipelineDescriptor descriptor = WGPU_RENDER_PIPELINE_DESCRIPTOR_INIT;
            descriptor.vertex.module = module.get();
            descriptor.vertex.entryPoint = ToWebGpu("vertexMain");
            descriptor.fragment = &fragment;
            return WebGpuRenderPipelinePtr(wgpuDeviceCreateRenderPipeline(device, &descriptor));
        }

    }  // namespace

    bool WebGpuCanvas::Create(WGPUInstance instance, WGPUDevice device, const char* selector, uint32_t width, uint32_t height) {
        WGPUEmscriptenSurfaceSourceCanvasHTMLSelector canvas = WGPU_EMSCRIPTEN_SURFACE_SOURCE_CANVAS_HTML_SELECTOR_INIT;
        canvas.selector = ToWebGpu(selector);
        WGPUSurfaceDescriptor descriptor = WGPU_SURFACE_DESCRIPTOR_INIT;
        descriptor.nextInChain = &canvas.chain;
        _surface.reset(wgpuInstanceCreateSurface(instance, &descriptor));
        if (!_surface) {
            LOG_ERROR("WebGpuCanvas: no WebGPU context from the canvas '{}'", selector);
            return false;
        }

        WGPUSurfaceCapabilities capabilities = WGPU_SURFACE_CAPABILITIES_INIT;
        if (wgpuSurfaceGetCapabilities(_surface.get(), nullptr, &capabilities) == WGPUStatus_Success && capabilities.formatCount > 0) {
            // The first is the one the browser composites without a conversion
            _format = capabilities.formats[0];
        }
        wgpuSurfaceCapabilitiesFreeMembers(capabilities);
        _viewFormat = SrgbViewOf(_format);
        if (_viewFormat == WGPUTextureFormat_Undefined) {
            LOG_ERROR("WebGpuCanvas: the canvas has no format with an sRGB view");
            return false;
        }

        _device = device;
        _pipeline = CreatePresentPipeline(device, _viewFormat);
        Configure(width, height);
        return true;
    }

    void WebGpuCanvas::Configure(uint32_t width, uint32_t height) {
        WGPUSurfaceConfiguration configuration = WGPU_SURFACE_CONFIGURATION_INIT;
        configuration.device = _device;
        configuration.format = _format;
        configuration.usage = WGPUTextureUsage_RenderAttachment;
        configuration.width = width;
        configuration.height = height;
        configuration.viewFormatCount = 1;
        configuration.viewFormats = &_viewFormat;
        configuration.alphaMode = WGPUCompositeAlphaMode_Opaque;
        configuration.presentMode = WGPUPresentMode_Fifo;
        wgpuSurfaceConfigure(_surface.get(), &configuration);
    }

    void WebGpuCanvas::SetSource(WGPUTextureView source) {
        const WebGpuBindGroupLayoutPtr layout(wgpuRenderPipelineGetBindGroupLayout(_pipeline.get(), 0));
        WGPUBindGroupEntry entry = WGPU_BIND_GROUP_ENTRY_INIT;
        entry.binding = 0;
        entry.textureView = source;
        WGPUBindGroupDescriptor descriptor = WGPU_BIND_GROUP_DESCRIPTOR_INIT;
        descriptor.layout = layout.get();
        descriptor.entryCount = 1;
        descriptor.entries = &entry;
        _source.reset(wgpuDeviceCreateBindGroup(_device, &descriptor));
    }

    void WebGpuCanvas::Present(WGPUCommandEncoder encoder, const WGPUPassTimestampWrites* timestamps) const {
        WGPUSurfaceTexture current = WGPU_SURFACE_TEXTURE_INIT;
        wgpuSurfaceGetCurrentTexture(_surface.get(), &current);
        if (!current.texture) {
            return;
        }
        // Released and not destroyed: the texture is the canvas's
        const UniquePtr<WGPUTextureImpl, WebGpuReleaser<&wgpuTextureRelease>> texture(current.texture);
        WGPUTextureViewDescriptor viewDescriptor = WGPU_TEXTURE_VIEW_DESCRIPTOR_INIT;
        viewDescriptor.format = _viewFormat;
        const WebGpuTextureViewPtr view(wgpuTextureCreateView(texture.get(), &viewDescriptor));

        WGPURenderPassColorAttachment attachment = WGPU_RENDER_PASS_COLOR_ATTACHMENT_INIT;
        attachment.view = view.get();
        attachment.loadOp = WGPULoadOp_Clear;
        attachment.storeOp = WGPUStoreOp_Store;
        WGPURenderPassDescriptor descriptor = WGPU_RENDER_PASS_DESCRIPTOR_INIT;
        descriptor.colorAttachmentCount = 1;
        descriptor.colorAttachments = &attachment;
        descriptor.timestampWrites = timestamps;
        const WebGpuRenderPassPtr pass(wgpuCommandEncoderBeginRenderPass(encoder, &descriptor));
        wgpuRenderPassEncoderSetPipeline(pass.get(), _pipeline.get());
        wgpuRenderPassEncoderSetBindGroup(pass.get(), 0, _source.get(), 0, nullptr);
        wgpuRenderPassEncoderDraw(pass.get(), kPresentVertexCount, 1, 0, 0);
        wgpuRenderPassEncoderEnd(pass.get());
    }

    void WebGpuCanvas::Destroy() {
        _source.reset();
        _pipeline.reset();
        if (_surface) {
            wgpuSurfaceUnconfigure(_surface.get());
            _surface.reset();
        }
        _device = nullptr;
        _format = WGPUTextureFormat_Undefined;
        _viewFormat = WGPUTextureFormat_Undefined;
    }

}  // namespace BECore
