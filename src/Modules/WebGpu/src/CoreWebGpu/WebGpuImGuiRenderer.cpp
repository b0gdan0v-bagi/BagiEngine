#include "WebGpuImGuiRenderer.h"

#include <BECore/Logger/LogEvent.h>
#include <BECore/Renderer/Gpu/GpuValidation.h>
#include <BECore/Renderer/Shader/BackendShaderIds.h>
#include <imgui.h>

namespace BECore {

    namespace {

        // The block of ImGui.slang
        struct ImGuiConstants {
            ImVec2 scale;
            ImVec2 translation;
        };

        // The vertex locations of ImGui.slang
        constexpr uint32_t kPositionLocation = 0;
        constexpr uint32_t kUvLocation = 1;
        constexpr uint32_t kColorLocation = 2;
        // No ring offset has to be a multiple of more for a vertex or an index
        constexpr uint32_t kGeometryAlignment = 4;
        constexpr const char* kBackendName = "imgui_impl_bagi_webgpu";
        constexpr ImGuiBackendFlags kBackendFlags = ImGuiBackendFlags_RendererHasVtxOffset | ImGuiBackendFlags_RendererHasTextures;
        constexpr WGPUIndexFormat kIndexFormat = sizeof(ImDrawIdx) == sizeof(uint16_t) ? WGPUIndexFormat_Uint16 : WGPUIndexFormat_Uint32;
        constexpr uint32_t kTexelBytes = 4;

        ImTextureID ToTextureId(WGPUTextureView view) {
            return static_cast<ImTextureID>(reinterpret_cast<uintptr_t>(view));
        }

        WGPUTextureView ToView(ImTextureID id) {
            return reinterpret_cast<WGPUTextureView>(static_cast<uintptr_t>(id));
        }

        PipelineDesc MakePipelineDesc() {
            PipelineDesc desc;
            desc.shader = BackendShaderIds::imGui;
            desc.vertexLayout.stride = sizeof(ImDrawVert);
            desc.vertexLayout.AddAttribute(kPositionLocation, VertexFormat::Float2, offsetof(ImDrawVert, pos));
            desc.vertexLayout.AddAttribute(kUvLocation, VertexFormat::Float2, offsetof(ImDrawVert, uv));
            desc.vertexLayout.AddAttribute(kColorLocation, VertexFormat::Unorm8x4, offsetof(ImDrawVert, col));
            desc.blend = BlendMode::Alpha;
            desc.frameConstantsSize = sizeof(ImGuiConstants);
            desc.debugName = BackendShaderIds::imGui;
            return desc;
        }

    }  // namespace

    bool WebGpuImGuiRenderer::Start(WGPUDevice device, const WGPULimits& limits, WebGpuResources& resources) {
        BE_PROFILE_SCOPE("WebGpu::ImGuiStart");
        _bindings.Initialize(device);
        // The pipeline is bound by no WebGpuDevice, so it takes the id none of them has
        std::expected<IntrusivePtr<WebGpuPipeline>, String> pipeline = WebGpuPipeline::Create(device, _bindings, 0, MakePipelineDesc());
        if (!pipeline) {
            LOG_ERROR("WebGPU: ImGui's pipeline: {}", pipeline.error());
            _bindings.Destroy();
            return false;
        }
        _pipeline = std::move(*pipeline);
        _device = device;
        _resources = &resources;
        _constants.Initialize(device, limits.minUniformBufferOffsetAlignment, limits.maxBufferSize);
        _geometry.Initialize(device, kGeometryAlignment, limits.maxBufferSize);

        ImGuiIO& io = ImGui::GetIO();
        io.BackendRendererName = kBackendName;
        io.BackendFlags |= kBackendFlags;
        ImGuiPlatformIO& platformIo = ImGui::GetPlatformIO();
        platformIo.Renderer_TextureMaxWidth = static_cast<int>(limits.maxTextureDimension2D);
        platformIo.Renderer_TextureMaxHeight = static_cast<int>(limits.maxTextureDimension2D);
        return true;
    }

    void WebGpuImGuiRenderer::Stop() {
        if (!IsStarted()) {
            return;
        }
        for (ImTextureData* texture : ImGui::GetPlatformIO().Textures) {
            // A texture of an atlas another context shares is that context's to destroy
            if (texture->RefCount == 1) {
                DestroyTexture(*texture);
            }
        }
        _textures.clear();
        _pipeline = {};
        _bindings.Destroy();
        _constants.Destroy();
        _geometry.Destroy();
        _device = nullptr;
        _resources = nullptr;

        ImGuiIO& io = ImGui::GetIO();
        io.BackendRendererName = nullptr;
        io.BackendFlags &= ~kBackendFlags;
        ImGui::GetPlatformIO().ClearRendererHandlers();
    }

    void WebGpuImGuiRenderer::BeginFrame() {
        _bindings.BeginFrame();
        _constants.BeginFrame();
        _geometry.BeginFrame();
    }

    void WebGpuImGuiRenderer::Upload(WGPUQueue queue) {
        _constants.Upload(queue);
        _geometry.Upload(queue);
    }

    void WebGpuImGuiRenderer::DestroyTexture(ImTextureData& texture) {
        const WGPUTextureView view = ToView(texture.GetTexID());
        const auto found = std::find_if(_textures.begin(), _textures.end(), [view](const UniquePtr<WebGpuOwnedImage>& image) { return image->GetView() == view; });
        if (found != _textures.end()) {
            _textures.erase_unsorted(found);
        }
        texture.SetTexID(ImTextureID_Invalid);
        texture.SetStatus(ImTextureStatus_Destroyed);
    }

    void WebGpuImGuiRenderer::UpdateTexture(WGPUQueue queue, ImTextureData& texture) {
        BE_PROFILE_SCOPE("WebGpu::ImGuiTexture");
        if (texture.Status == ImTextureStatus_WantDestroy) {
            // Not before a frame that does not draw it
            if (texture.UnusedFrames > 0) {
                DestroyTexture(texture);
            }
            return;
        }
        const bool create = texture.Status == ImTextureStatus_WantCreate;
        if (!create && texture.Status != ImTextureStatus_WantUpdates) {
            return;
        }
        ASSERT(texture.Format == ImTextureFormat_RGBA32, "ImGui makes RGBA textures unless asked for others");
        const int x = create ? 0 : texture.UpdateRect.x;
        const int y = create ? 0 : texture.UpdateRect.y;
        const auto width = static_cast<uint32_t>(create ? texture.Width : texture.UpdateRect.w);
        const auto height = static_cast<uint32_t>(create ? texture.Height : texture.UpdateRect.h);

        WGPUTexelCopyTextureInfo destination = WGPU_TEXEL_COPY_TEXTURE_INFO_INIT;
        if (create) {
            // Not sRGB: the texels are taken as they are, as the other backends take ImGui's atlas
            constexpr WGPUTextureUsage kUsage = WGPUTextureUsage_TextureBinding | WGPUTextureUsage_CopyDst;
            UniquePtr<WebGpuOwnedImage> image = MakeUnique<WebGpuOwnedImage>(*_resources, CreateWebGpuImage(_device, WGPUTextureFormat_RGBA8Unorm, width, height, 1, kUsage));
            texture.SetTexID(ToTextureId(image->GetView()));
            destination.texture = image->GetTexture();
            _textures.push_back(std::move(image));
        } else {
            const WGPUTextureView view = ToView(texture.GetTexID());
            const auto found = std::find_if(_textures.begin(), _textures.end(), [view](const UniquePtr<WebGpuOwnedImage>& image) { return image->GetView() == view; });
            ASSERT(found != _textures.end(), "ImGui updates a texture it had made");
            if (found == _textures.end()) {
                return;
            }
            destination.texture = (*found)->GetTexture();
        }
        destination.origin = {static_cast<uint32_t>(x), static_cast<uint32_t>(y), 0};
        // The rows of the rect are as far apart as those of the whole texture, and the last one ends with the rect
        const uint32_t pitch = static_cast<uint32_t>(texture.Width) * kTexelBytes;
        WGPUTexelCopyBufferLayout layout = WGPU_TEXEL_COPY_BUFFER_LAYOUT_INIT;
        layout.bytesPerRow = pitch;
        layout.rowsPerImage = height;
        const WGPUExtent3D size{width, height, 1};
        wgpuQueueWriteTexture(queue, &destination, texture.GetPixelsAt(x, y), static_cast<size_t>(height - 1) * pitch + width * kTexelBytes, &layout, &size);
        texture.SetStatus(ImTextureStatus_OK);
    }

    void WebGpuImGuiRenderer::Render(ImDrawData& drawData, WGPUQueue queue, WGPURenderPassEncoder pass, uint32_t width, uint32_t height) {
        if (!IsStarted()) {
            return;
        }
        if (drawData.Textures != nullptr) {
            for (ImTextureData* texture : *drawData.Textures) {
                if (texture->Status != ImTextureStatus_OK) {
                    UpdateTexture(queue, *texture);
                }
            }
        }
        const float pixelsWide = drawData.DisplaySize.x * drawData.FramebufferScale.x;
        const float pixelsHigh = drawData.DisplaySize.y * drawData.FramebufferScale.y;
        const Optional<Rect> viewport = ViewportInTarget(Rect{0.0f, 0.0f, pixelsWide, pixelsHigh}, width, height);
        if (!viewport) {
            return;
        }

        ImGuiConstants constants;
        constants.scale = ImVec2(2.0f / drawData.DisplaySize.x, 2.0f / drawData.DisplaySize.y);
        constants.translation = ImVec2(-1.0f - drawData.DisplayPos.x * constants.scale.x, -1.0f - drawData.DisplayPos.y * constants.scale.y);
        const Optional<WebGpuRingRange> constantsRange = _constants.Add({reinterpret_cast<const std::byte*>(&constants), sizeof(constants)});
        const WGPURenderPipeline pipeline = _pipeline->GetHandle(_device, _bindings, 0);
        if (!constantsRange || pipeline == nullptr) {
            return;  // logged
        }
        const WGPUBindGroup constantsGroup = _bindings.FindConstantsGroup(sizeof(constants), 0, 0, *constantsRange, {}, {});
        const auto setUpState = [&] {
            wgpuRenderPassEncoderSetPipeline(pass, pipeline);
            wgpuRenderPassEncoderSetViewport(pass, viewport->x, viewport->y, viewport->w, viewport->h, 0.0f, 1.0f);
            wgpuRenderPassEncoderSetBindGroup(pass, 0, constantsGroup, 1, &constantsRange->offset);
        };
        setUpState();
        // The view of group 1, null before the first
        WGPUTextureView boundView = nullptr;

        for (const ImDrawList* list : drawData.CmdLists) {
            const Span<const std::byte> vertexBytes(reinterpret_cast<const std::byte*>(list->VtxBuffer.Data), static_cast<size_t>(list->VtxBuffer.size_in_bytes()));
            const Span<const std::byte> indexBytes(reinterpret_cast<const std::byte*>(list->IdxBuffer.Data), static_cast<size_t>(list->IdxBuffer.size_in_bytes()));
            if (vertexBytes.empty() || indexBytes.empty()) {
                continue;
            }
            const Optional<WebGpuRingRange> vertices = _geometry.Add(vertexBytes);
            const Optional<WebGpuRingRange> indices = _geometry.Add(indexBytes);
            if (!vertices || !indices) {
                continue;  // logged
            }
            const auto setGeometry = [&] {
                wgpuRenderPassEncoderSetVertexBuffer(pass, 0, vertices->buffer, vertices->offset, vertexBytes.size());
                wgpuRenderPassEncoderSetIndexBuffer(pass, indices->buffer, kIndexFormat, indices->offset, indexBytes.size());
            };
            setGeometry();

            for (const ImDrawCmd& command : list->CmdBuffer) {
                if (command.UserCallback != nullptr) {
                    if (command.UserCallback == ImDrawCallback_ResetRenderState) {
                        setUpState();
                        setGeometry();
                        boundView = nullptr;
                    } else {
                        command.UserCallback(list, &command);
                    }
                    continue;
                }
                // The clip rect in pixels of the target, whose row 0 is ImGui's top
                const float left = (command.ClipRect.x - drawData.DisplayPos.x) * drawData.FramebufferScale.x;
                const float top = (command.ClipRect.y - drawData.DisplayPos.y) * drawData.FramebufferScale.y;
                const float right = (command.ClipRect.z - drawData.DisplayPos.x) * drawData.FramebufferScale.x;
                const float bottom = (command.ClipRect.w - drawData.DisplayPos.y) * drawData.FramebufferScale.y;
                const Optional<GpuPixelRect> scissor = ScissorInTarget(Rect{left, top, right - left, bottom - top}, width, height);
                if (!scissor) {
                    continue;
                }
                // Null: the id of a render target whose backend is gone
                const WGPUTextureView view = ToView(command.GetTexID());
                if (view == nullptr) {
                    continue;
                }
                if (view != boundView) {
                    const uint64_t serial = _resources->FindSerial(view);
                    if (serial == 0) {
                        continue;
                    }
                    WebGpuBindings::Textures textures;
                    textures.count = 1;
                    textures.serials[0] = serial;
                    textures.views[0] = view;
                    wgpuRenderPassEncoderSetBindGroup(pass, 1, _bindings.FindTextureGroup(textures), 0, nullptr);
                    boundView = view;
                }
                wgpuRenderPassEncoderSetScissorRect(pass, scissor->x, scissor->y, scissor->width, scissor->height);
                wgpuRenderPassEncoderDrawIndexed(pass, command.ElemCount, 1, command.IdxOffset, static_cast<int32_t>(command.VtxOffset), 0);
            }
        }
    }

}  // namespace BECore
