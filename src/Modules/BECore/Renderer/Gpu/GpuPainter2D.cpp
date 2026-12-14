#include "GpuPainter2D.h"

#include <BECore/GameManager/CoreManager.h>
#include <BECore/Logger/LogEvent.h>
#include <BECore/Renderer/GeometryVertex.h>
#include <BECore/Renderer/Gpu/PipelineRemake.h>
#include <BECore/Renderer/IRenderer.h>
#include <BECore/Renderer/Material/MaterialResource.h>
#include <BECore/Renderer/RenderBatch.h>
#include <BECore/Renderer/Shader/ShaderLibrary.h>
#include <BECore/Renderer/SpriteVertexData.h>
#include <BECore/Time/Time.h>

namespace BECore {

    namespace {

        constexpr uint32_t kImageSlot = 0;
        constexpr float kNearPlane = -1.0f;  // the triangles lie at z = 0, in the middle of the depth range
        constexpr float kFarPlane = 1.0f;
        constexpr uint8_t kWhiteByte = 255;
        constexpr uint32_t kWhitePixelBytes = 4;

        // A GeometryVertex goes to the device as it is
        static_assert(sizeof(GeometryVertex) == 20);
        static_assert(offsetof(GeometryVertex, x) == 0 && offsetof(GeometryVertex, y) == sizeof(float));
        static_assert(offsetof(GeometryVertex, color) == 2 * sizeof(float) && sizeof(Color) == kUnorm8x4Bytes);
        static_assert(offsetof(Color, r) == 0 && offsetof(Color, g) == 1 && offsetof(Color, b) == 2 && offsetof(Color, a) == 3);
        static_assert(offsetof(GeometryVertex, u) == offsetof(GeometryVertex, color) + sizeof(Color) && offsetof(GeometryVertex, v) == offsetof(GeometryVertex, u) + sizeof(float));
        static_assert(sizeof(int) == sizeof(uint32_t), "the indices of a batch go to the device as they are");

        VertexLayout MakeGeometryVertexLayout() {
            VertexLayout layout;
            layout.stride = sizeof(GeometryVertex);
            layout.AddAttribute(kDraw2DPositionLocation, VertexFormat::Float2, offsetof(GeometryVertex, x));
            layout.AddAttribute(kDraw2DColorLocation, VertexFormat::Unorm8x4, offsetof(GeometryVertex, color));
            layout.AddAttribute(kDraw2DUvLocation, VertexFormat::Float2, offsetof(GeometryVertex, u));
            return layout;
        }

        /// The layout of SpriteGpuVertex: a GeometryVertex with SpriteVertexData behind it
        VertexLayout MakeSpriteVertexLayout() {
            VertexLayout layout = MakeGeometryVertexLayout();
            layout.stride = sizeof(SpriteGpuVertex);
            constexpr auto kData = static_cast<uint32_t>(offsetof(SpriteGpuVertex, data));
            layout.AddAttribute(kSprite2DBoundsLocation, VertexFormat::Float4, kData + offsetof(SpriteVertexData, bounds));
            layout.AddAttribute(kSprite2DValuesLocation, VertexFormat::Float4, kData + offsetof(SpriteVertexData, values));
            return layout;
        }

        bool IsSame(const GpuPixelRect& a, const GpuPixelRect& b) {
            return a.x == b.x && a.y == b.y && a.width == b.width && a.height == b.height;
        }

    }  // namespace

    PipelineDesc GpuPainter2D::MakePipelineDesc(BlendMode blend) {
        PipelineDesc desc;
        desc.shader = ShaderIds::draw2D;
        desc.vertexLayout = MakeGeometryVertexLayout();
        desc.blend = blend;
        desc.frameConstantsSize = sizeof(Draw2DConstants);
        desc.debugName = ShaderIds::draw2D;
        return desc;
    }

    PipelineDesc GpuPainter2D::MakeSpritePipelineDesc(ShaderId shader, BlendMode blend, uint32_t drawConstantsSize) {
        PipelineDesc desc;
        desc.shader = shader;
        desc.vertexLayout = MakeSpriteVertexLayout();
        desc.blend = blend;
        desc.frameConstantsSize = sizeof(Draw2DConstants);
        desc.drawConstantsSize = drawConstantsSize;
        desc.debugName = shader;
        return desc;
    }

    Draw2DConstants GpuPainter2D::MakeConstants(uint32_t width, uint32_t height, bool srgbTarget, float gameTime) {
        // The bottom edge is the far end of the pixels, since their Y points down
        return {Mat4::Orthographic(0.0f, static_cast<float>(width), static_cast<float>(height), 0.0f, kNearPlane, kFarPlane), Vec4(srgbTarget ? 1.0f : 0.0f, gameTime, 0.0f, 0.0f)};
    }

    void GpuPainter2D::NewPass(uint32_t width, uint32_t height, bool srgbTarget) {
        _width = width;
        _height = height;
        _constants = MakeConstants(width, height, srgbTarget, static_cast<float>(CoreManager::GetTime().GetTotalTime()));
        _bound = {};
    }

    void GpuPainter2D::Draw(IRenderer& renderer, IGpuDevice& device, const RenderBatch& batch, const Optional<Rect>& clip) {
        if (batch.IsEmpty()) {
            return;
        }
        const Rect whole{0.0f, 0.0f, static_cast<float>(_width), static_cast<float>(_height)};
        const Optional<GpuPixelRect> scissor = ScissorInTarget(clip.value_or(whole), _width, _height);
        if (!scissor) {
            return;
        }
        if (_device.Get() != &device) {
            Reset();
            _device = IntrusivePtr<IGpuDevice>(&device);
        }
        FollowShaderReplacements(device);
        ITexture* const image = batch.texture ? batch.texture.Get() : FindWhiteTexture(renderer);
        if (image == nullptr || (batch.material && DrawWithMaterial(renderer, device, batch, *image, *scissor))) {
            return;
        }
        IGpuPipeline* const pipeline = FindPipeline(device, batch.blend);
        if (pipeline == nullptr) {
            return;
        }
        BindPipeline(device, *pipeline);
        BindTexture(device, kImageSlot, *image);
        Submit(device, {reinterpret_cast<const std::byte*>(batch.vertices.data()), batch.vertices.size() * sizeof(GeometryVertex)}, batch, *scissor);
    }

    bool GpuPainter2D::DrawWithMaterial(IRenderer& renderer, IGpuDevice& device, const RenderBatch& batch, ITexture& image, const GpuPixelRect& scissor) {
        MaterialResource& material = *batch.material;
        // It may have been reloaded since the batch was gathered
        if (!material.PrepareForSprite()) {
            return false;
        }
        const Span<const uint8_t> constants = material.GetConstants();
        const SpritePipelines::Entry* const sprite = _sprites.Find(device, {material.GetShader(), batch.blend, static_cast<uint32_t>(constants.size())});
        if (sprite == nullptr) {
            return false;
        }
        Array<ITexture*, kMaxShaderTextureSlots> textures{&image};
        for (uint32_t slot = kImageSlot + 1; slot < sprite->textureCount; ++slot) {
            ITexture* const named = material.FindTexture(sprite->textureNames[slot]);
            textures[slot] = named != nullptr ? named : FindWhiteTexture(renderer);
            if (textures[slot] == nullptr) {
                return false;
            }
        }
        BindPipeline(device, *sprite->pipeline);
        if (!constants.empty()) {
            device.SetConstants(ConstantsSlot::Draw, {reinterpret_cast<const std::byte*>(constants.data()), constants.size()});
        }
        for (uint32_t slot = 0; slot < textures.size(); ++slot) {
            if (textures[slot] != nullptr) {
                BindTexture(device, slot, *textures[slot]);
            }
        }
        _spriteVertices.clear();
        _spriteVertices.reserve(batch.vertices.size());
        for (size_t i = 0; i < batch.vertices.size(); ++i) {
            _spriteVertices.push_back(SpriteGpuVertex{batch.vertices[i], batch.data[i]});
        }
        Submit(device, {reinterpret_cast<const std::byte*>(_spriteVertices.data()), _spriteVertices.size() * sizeof(SpriteGpuVertex)}, batch, scissor);
        return true;
    }

    void GpuPainter2D::BindPipeline(IGpuDevice& device, IGpuPipeline& pipeline) {
        if (_bound.pipeline != &pipeline) {
            device.SetPipeline(pipeline);
            device.SetConstants(ConstantsSlot::Frame, {reinterpret_cast<const std::byte*>(&_constants), sizeof(_constants)});
            _bound.pipeline = &pipeline;
        }
    }

    void GpuPainter2D::BindTexture(IGpuDevice& device, uint32_t slot, ITexture& texture) {
        if (_bound.textures[slot] != &texture) {
            device.SetTexture(slot, texture);
            _bound.textures[slot] = &texture;
        }
    }

    void GpuPainter2D::Submit(IGpuDevice& device, Span<const std::byte> vertices, const RenderBatch& batch, const GpuPixelRect& scissor) {
        if (!_bound.scissor || !IsSame(*_bound.scissor, scissor)) {
            device.SetScissor(Rect{static_cast<float>(scissor.x), static_cast<float>(scissor.y), static_cast<float>(scissor.width), static_cast<float>(scissor.height)});
            _bound.scissor = scissor;
        }
        device.SetFrameGeometry(vertices, {reinterpret_cast<const uint32_t*>(batch.indices.data()), batch.indices.size()});
        device.DrawIndexed(static_cast<uint32_t>(batch.indices.size()), 0, 0);
    }

    void GpuPainter2D::Reset() {
        _bound = {};
        _white = {};
        _whiteFailed = false;
        _pipelines = {};
        _pipelineFailed = {};
        _sprites.Clear();
        _device = {};
    }

    void GpuPainter2D::FollowShaderReplacements(IGpuDevice& device) {
        const ShaderLibrary& library = CoreManager::GetShaderLibrary();
        const uint64_t revision = library.GetRevision();
        if (revision == _shaderRevision) {
            return;
        }
        for (IntrusivePtr<IGpuPipeline>& pipeline : _pipelines) {
            RemakeIfShaderReplaced(device, library, _shaderRevision, pipeline);
        }
        _sprites.FollowShaderReplacements(device, _shaderRevision);
        _pipelineFailed = {};
        _bound.pipeline = nullptr;  // a new pipeline may lie at the address of the one it replaced
        _shaderRevision = revision;
    }

    IGpuPipeline* GpuPainter2D::FindPipeline(IGpuDevice& device, BlendMode blend) {
        const auto index = static_cast<size_t>(blend);
        IntrusivePtr<IGpuPipeline>& pipeline = _pipelines[index];
        if (!pipeline && !_pipelineFailed[index]) {
            std::expected<IntrusivePtr<IGpuPipeline>, String> made = device.CreatePipeline(MakePipelineDesc(blend));
            if (made) {
                pipeline = std::move(*made);
            } else {
                _pipelineFailed[index] = true;
                LOG_ERROR("GpuPainter2D: no pipeline for the blend mode {}, its draws are dropped: {}", EnumUtils<BlendMode>::ToString(blend), made.error());
            }
        }
        return pipeline.Get();
    }

    ITexture* GpuPainter2D::FindWhiteTexture(IRenderer& renderer) {
        if (!_white && !_whiteFailed) {
            const Array<uint8_t, kWhitePixelBytes> pixel{kWhiteByte, kWhiteByte, kWhiteByte, kWhiteByte};
            _white = renderer.CreateTexture(pixel.data(), 1, 1, TextureMips::None());
            if (!_white) {
                _whiteFailed = true;
                LOG_ERROR("GpuPainter2D: no white texture, so nothing without a texture is drawn");
            }
        }
        return _white.Get();
    }

}  // namespace BECore
