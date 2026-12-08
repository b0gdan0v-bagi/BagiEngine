#include <BECore/GameManager/CoreManager.h>
#include <BECore/Profiler/FrameStats/FrameStatsCollector.h>
#include <BECore/Renderer/IRenderer.h>
#include <BECore/Renderer/ITexture.h>
#include <Generated/IRenderer.gen.hpp>

namespace BECore {

    IRenderer::IRenderer() {
        static std::atomic<uint64_t> nextId{1};
        _id = nextId.fetch_add(1, std::memory_order_relaxed);
    }

    void PendingCapture::Replace(CaptureCallback newCallback, IntrusivePtr<IRenderTarget> newTarget) {
        // The new request is in place before the old callback runs, which may ask again
        CaptureCallback superseded = std::move(callback);
        callback = std::move(newCallback);
        target = callback ? std::move(newTarget) : IntrusivePtr<IRenderTarget>();
        if (superseded) {
            superseded(std::unexpected(String("the capture was replaced by a newer request")));
        }
    }

    void PendingCapture::Answer(CaptureResult result) {
        CaptureCallback answered = std::move(callback);
        target = {};
        if (answered) {
            answered(std::move(result));
        }
    }

    void IRenderer::RequestCapture(CaptureCallback callback) {
        if (callback) {
            callback(std::unexpected(String("this renderer backend cannot read its output back")));
        }
    }

    void IRenderer::RequestTargetCapture(IntrusivePtr<IRenderTarget> /*target*/, CaptureCallback callback) {
        if (callback) {
            callback(std::unexpected(String("this renderer backend cannot read a render target back")));
        }
    }

    String IRenderer::GetNoGpuDeviceReason() const {
        return String("this renderer backend has no GPU device");
    }

    std::expected<PixelBuffer, String> IRenderer::DecodeImage(Span<const uint8_t> /*encoded*/, uint32_t /*maxSide*/) {
        return std::unexpected(Format("{} decodes no images", GetTypeMeta().typeName));
    }

    IntrusivePtr<ITexture> IRenderer::CreateDataTexture(const uint8_t* /*rgba*/, uint32_t /*width*/, uint32_t /*height*/) {
        return {};
    }

    std::expected<IGpuDevice*, String> RequireGpuDevice(IRenderer& renderer) {
        if (IGpuDevice* device = renderer.GetGpuDevice()) {
            return device;
        }
        return std::unexpected(Format("{} cannot draw in 3D: {}", renderer.GetTypeMeta().typeName, renderer.GetNoGpuDeviceReason()));
    }

    RenderCounters IRenderer::TakeRenderCounters() {
        const RenderCounters taken = _counters;
        _counters = {};
        _lastCountedTexture = nullptr;  // the first textured draw of the next frame is a switch
        return taken;
    }

    RenderQuad IRenderer::MakeQuad(ITexture* texture, const Rect* srcRect, const Rect& rect, const Color& color, const DrawTransform& transform) const {
        const ViewTransform& view = _viewTransform;
        RenderQuad quad;
        quad.texture = texture;
        quad.source = srcRect;
        quad.destination = view.ToOutput(rect.x, rect.y, rect.w, rect.h);
        quad.color = ApplyOpacity(color);
        quad.rotation = transform.rotation;
        quad.pivotX = (transform.pivotX - rect.x) * view.scale;
        quad.pivotY = (transform.pivotY - rect.y) * view.scale;
        quad.flipX = transform.flipX;
        quad.flipY = transform.flipY;
        quad.unitRect = rect;
        quad.unitPivot = Vec2{transform.pivotX, transform.pivotY};
        quad.view = view;
        return quad;
    }

    void IRenderer::DrawFilledRect(float x, float y, float w, float h, const Color& color) {
        if (AcceptsDraws()) {
            DrawQuad(MakeQuad(nullptr, nullptr, Rect{x, y, w, h}, color, DrawTransform{}));
        }
    }

    void IRenderer::DrawTexture(ITexture& texture, const Rect* srcRect, float dstX, float dstY, float dstW, float dstH, const Color& tint) {
        if (AcceptsDraws()) {
            DrawQuad(MakeQuad(&texture, srcRect, Rect{dstX, dstY, dstW, dstH}, tint, DrawTransform{}));
        }
    }

    void IRenderer::DrawTransformedRect(float x, float y, float w, float h, const Color& color, const DrawTransform& transform) {
        if (AcceptsDraws()) {
            DrawQuad(MakeQuad(nullptr, nullptr, Rect{x, y, w, h}, color, transform));
        }
    }

    void IRenderer::DrawTransformedTexture(ITexture& texture, const Rect* srcRect, float dstX, float dstY, float dstW, float dstH, const Color& tint, const DrawTransform& transform) {
        if (AcceptsDraws()) {
            DrawQuad(MakeQuad(&texture, srcRect, Rect{dstX, dstY, dstW, dstH}, tint, transform));
        }
    }

    void IRenderer::DrawQuad(const RenderQuad& quad) {
        if (_batchingEnabled) {
            if (MayGather(quad)) {
                AppendQuad(quad);
                return;
            }
            Flush(BatchBreak::Unbatched);
        }
        // A native form may draw an upright texture without asking its size; a turned or mirrored one needs it
        if (quad.texture != nullptr && quad.IsTransformed() && (quad.texture->GetWidth() <= 0.0f || quad.texture->GetHeight() <= 0.0f)) {
            return;
        }
        DrawQuadNow(quad);
    }

    void IRenderer::DrawQuadNow(const RenderQuad& quad) {
        const Optional<Array<Vec2, 4>> uvs = quad.MakeUvs();
        if (!uvs) {
            return;
        }
        _immediate.texture = IntrusivePtr<ITexture>(quad.texture);
        _immediate.blend = _blendMode;
        _immediate.AddQuad(quad.MakeCorners(), *uvs, quad.color);
        IRenderer::DrawGeometryNow(_immediate);
        _immediate.Reset();
    }

    void IRenderer::DrawGeometry(ITexture* texture, Span<const GeometryVertex> vertices, Span<const int> indices, float translateX, float translateY) {
        if (!AcceptsDraws() || vertices.empty() || indices.size() < kIndicesPerTriangle) {
            return;
        }
        const int vertexCount = static_cast<int>(vertices.size());
        for (const int index : indices) {
            if (index < 0 || index >= vertexCount) {
                LOG_ERROR("IRenderer: DrawGeometry got the index {} for {} vertices, so nothing is drawn", index, vertexCount);
                return;
            }
        }
        const Span<const int> triangles = indices.first(indices.size() - indices.size() % kIndicesPerTriangle);

        if (_batchingEnabled) {
            if (MayGatherGeometry()) {
                if (OpenBatch(texture, vertices.size(), 0)) {
                    AppendTriangles(_batch, vertices, triangles, translateX, translateY);
                    CountPrimitive(triangles.size() / kIndicesPerTriangle);
                }
                return;
            }
            Flush(BatchBreak::Unbatched);
        }
        _immediate.texture = IntrusivePtr<ITexture>(texture);
        _immediate.blend = _blendMode;
        AppendTriangles(_immediate, vertices, triangles, translateX, translateY);
        DrawGeometryNow(_immediate);
        _immediate.Reset();
    }

    void IRenderer::AppendTriangles(RenderBatch& batch, Span<const GeometryVertex> vertices, Span<const int> triangles, float translateX, float translateY) const {
        const int first = static_cast<int>(batch.vertices.size());
        for (const GeometryVertex& vertex : vertices) {
            batch.vertices.push_back(GeometryVertex{(vertex.x + translateX) * _viewTransform.scale + _viewTransform.offsetX, (vertex.y + translateY) * _viewTransform.scale + _viewTransform.offsetY,
                                                    ApplyOpacity(vertex.color), vertex.u, vertex.v});
        }
        for (const int index : triangles) {
            batch.indices.push_back(first + index);
        }
    }

    void IRenderer::DrawGeometryNow(const RenderBatch& draw) {
        if (draw.texture && !CanDrawTexture(*draw.texture)) {
            return;
        }
        CountDraw(draw.texture.Get(), draw.indices.size() / kIndicesPerTriangle);
        SubmitBatch(draw);
    }

    void IRenderer::AppendQuad(const RenderQuad& quad) {
        const Optional<Array<Vec2, 4>> uvs = quad.MakeUvs();
        if (uvs && OpenBatch(quad.texture, uvs->size(), 1)) {
            _batch.AddQuad(quad.MakeCorners(), *uvs, quad.color);
            CountPrimitive(kQuadTriangles);
        }
    }

    bool IRenderer::OpenBatch(ITexture* texture, size_t vertexCount, uint32_t quads) {
        const BlendMode blend = _blendMode;
        const bool open = !_batch.IsEmpty();
        const bool sameTexture = open && _batch.texture.Get() == texture;
        const bool sameKey = sameTexture && _batch.blend == blend;
        // Asked when a draw opens a batch for a texture; a refused one is dropped without disturbing the batch that is open
        if (!sameKey && texture != nullptr && !CanDrawTexture(*texture)) {
            return false;
        }
        if (open && !sameKey) {
            Flush(sameTexture ? BatchBreak::Blend : BatchBreak::Texture);
        } else if (open && (_batch.quads + quads > kMaxBatchQuads || _batch.vertices.size() + vertexCount > kMaxBatchVertices)) {
            Flush(BatchBreak::Full);
        }
        if (_batch.IsEmpty()) {
            _batch.texture = IntrusivePtr<ITexture>(texture);
            _batch.blend = blend;
        }
        return true;
    }

    void IRenderer::Flush(BatchBreak reason) {
        if (_batch.IsEmpty()) {
            return;
        }
        CountSubmission(_batch.texture.Get());
        {
            Optional<FrameStatsCollector::StageScope> timed;
            if (_countersPaused == 0) {
                ++_counters.batchBreaks[+reason];
                timed.emplace(CoreManager::GetFrameStats(), FrameStage::Submit);
            }
            SubmitBatch(_batch);
        }
        _batch.Reset();
    }

    void IRenderer::SetBatchingEnabled(bool enabled) {
        if (!enabled) {
            Flush();
        }
        _batchingEnabled = enabled;
    }

    void IRenderer::PauseCounters() {
        Flush();
        ++_countersPaused;
    }

    void IRenderer::ResumeCounters() {
        Flush();
        --_countersPaused;
    }

    void IRenderer::PushClipRect(const Rect& rect) {
        Flush(BatchBreak::Clip);  // the batch was drawn under the clip that is about to change
        Rect clip = rect;
        if (!_clipStack.empty()) {
            const Rect& outer = _clipStack.back();
            const float left = std::max(clip.x, outer.x);
            const float top = std::max(clip.y, outer.y);
            const float right = std::min(clip.x + clip.w, outer.x + outer.w);
            const float bottom = std::min(clip.y + clip.h, outer.y + outer.h);
            clip = Rect{left, top, std::max(0.0f, right - left), std::max(0.0f, bottom - top)};
        } else if (clip.w < 0.0f || clip.h < 0.0f) {
            clip = Rect{clip.x, clip.y, std::max(0.0f, clip.w), std::max(0.0f, clip.h)};
        }
        _clipStack.push_back(clip);
        OnClipRectChanged();
    }

    void IRenderer::PopClipRect() {
        Flush(BatchBreak::Clip);
        ASSERT(!_clipStack.empty(), "PopClipRect without a matching PushClipRect");
        if (_clipStack.empty()) {
            return;
        }
        _clipStack.pop_back();
        OnClipRectChanged();
    }

    Optional<Rect> IRenderer::GetClipRect() const {
        if (_clipStack.empty()) {
            return std::nullopt;
        }
        return _clipStack.back();
    }

    bool IRenderer::IsClipEmpty() const {
        return !_clipStack.empty() && _clipStack.back().IsEmpty();
    }

}  // namespace BECore
