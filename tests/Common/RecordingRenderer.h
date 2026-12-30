#pragma once

#include <BECore/Math/Color.h>
#include <BECore/Math/Rect.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/PoolString/StaticPoolString.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/RefCounted/New.h>
#include <BECore/Renderer/Gpu/IGpuDevice.h>
#include <BECore/Renderer/HdrImage.h>
#include <BECore/Renderer/IRenderTarget.h>
#include <BECore/Renderer/IRenderer.h>
#include <BECore/Renderer/ITexture.h>
#include <BECore/Renderer/TexelContent.h>
#include <BECore/Renderer/TextureMips.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <BECore/Utils/MoveOnlyFunction.h>
#include <Common/RecordedRenderTarget.h>
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <utility>

namespace BECore::Tests {

    /// A texture that holds the pixels it was made from. Made by RecordingRenderer::CreateTexture() and CreateDataTexture().
    class RecordedTexture : public ITexture {
    public:
        RecordedTexture(Vector<uint8_t> rgba, uint32_t width, uint32_t height, TextureMips mips = TextureMips::Full(), TexelContent content = TexelContent::Color, IntrusivePtr<LiveCounts> live = {})
            : _rgba(std::move(rgba)), _width(width), _height(height), _requestedMips(mips), _content(content), _live(std::move(live), LiveKind::Texture, _rgba.size()) {}

        ResourceState GetState() const override {
            return ResourceState::Loaded;
        }
        PoolString GetPath() const override {
            return "<recorded>"_intern;
        }
        uint64_t GetMemoryUsage() const override {
            return _rgba.size();
        }
        PoolString GetTypeName() const override {
            return "RecordedTexture"_intern;
        }
        float GetWidth() const override {
            return static_cast<float>(_width);
        }
        float GetHeight() const override {
            return static_cast<float>(_height);
        }
        void* GetNativeHandle() const override {
            return nullptr;
        }

        const Vector<uint8_t>& GetPixels() const {
            return _rgba;
        }

        /// What CreateTexture() was asked for; the texture keeps level 0 alone
        [[nodiscard]] TextureMips GetRequestedMips() const {
            return _requestedMips;
        }

        /// Data for a texture of CreateDataTexture()
        [[nodiscard]] TexelContent GetContent() const {
            return _content;
        }

    private:
        Vector<uint8_t> _rgba;
        uint32_t _width = 0;
        uint32_t _height = 0;
        TextureMips _requestedMips;
        TexelContent _content = TexelContent::Color;
        LiveEntry _live;
    };

    /// A texture that holds the half floats and the levels it was made from. Made by RecordingRenderer::CreateHdrTexture().
    class RecordedHdrTexture : public ITexture {
    public:
        explicit RecordedHdrTexture(const HdrImage& image, IntrusivePtr<LiveCounts> live = {})
            : _texels(image.texels.begin(), image.texels.end()), _width(image.width), _height(image.height), _levelCount(image.levelCount),
              _live(std::move(live), LiveKind::Texture, _texels.size() * sizeof(uint16_t)) {}

        ResourceState GetState() const override {
            return ResourceState::Loaded;
        }
        PoolString GetPath() const override {
            return TexturePaths::memory;
        }
        uint64_t GetMemoryUsage() const override {
            return _texels.size() * sizeof(uint16_t);
        }
        PoolString GetTypeName() const override {
            return "RecordedHdrTexture"_intern;
        }
        float GetWidth() const override {
            return static_cast<float>(_width);
        }
        float GetHeight() const override {
            return static_cast<float>(_height);
        }
        uint32_t GetMipLevelCount() const override {
            return _levelCount;
        }
        void* GetNativeHandle() const override {
            return nullptr;
        }

        /// All levels, packed as `HdrImage::texels` has them
        [[nodiscard]] const Vector<uint16_t>& GetTexels() const {
            return _texels;
        }

    private:
        Vector<uint16_t> _texels;
        uint32_t _width = 0;
        uint32_t _height = 0;
        uint32_t _levelCount = 1;
        LiveEntry _live;
    };

    CORE_ENUM(DrawKind, uint8_t, Rect, Texture, Geometry, Batch)

    /// One draw made at once (a rect, a texture or geometry; a turned or mirrored quad is geometry) or one submitted batch, as the backend sees it
    struct DrawCall {
        DrawKind kind = DrawKind::Rect;
        Rect rect;    ///< the destination in output pixels, after the view transform; for geometry the box around its vertices
        Color color;  ///< the fill color of a rect, the tint of a texture, the color of the first vertex of geometry
        const ITexture* texture = nullptr;
        Optional<Rect> source;                       ///< the source rect of a texture draw, as it was passed
        Optional<Rect> clip;                         ///< the clip in effect for this call
        BlendMode blend = BlendMode::Alpha;          ///< the blend mode in effect for this call
        const MaterialResource* material = nullptr;  ///< geometry and batch: the sprite material, compared only
        Vector<SpriteVertexData> data;               ///< with a material: one per vertex
        Vector<GeometryVertex> vertices;             ///< geometry and batch: the vertices with their positions in output pixels (translation and view transform applied)
        Vector<int> indices;                         ///< the indices of the whole triangles; in a batch counted from its first vertex
        uint32_t quads = 0;                          ///< batch: how many quads it holds
        const IRenderTarget* target = nullptr;       ///< the render target bound for this call, compared only; null: the back buffer
    };

    /**
     * @brief An IRenderer that draws nothing, records what it was asked to draw and reports a settable output size.
     *
     * Needs no window or GPU, so layout and draw-order tests can run anywhere. It is handed the draws as a backend is (output pixels, the
     * opacity applied) and records them with the clip in effect. Textures it makes keep their pixels.
     *
     * It draws no sprite material, like the SDL renderer, until `canDrawMaterials` is set; then an upright quad with a material made at once is
     * recorded as geometry, which says the material and the vertex data.
     *
     * Batching is off until SetBatchingEnabled(true); then the draws the renderer gathers become DrawKind::Batch calls that are recorded in
     * `calls` where the batch was submitted, so a test reads the order a backend would see. The frame and target calls submit the open batch
     * first, as a backend does.
     *
     * CreateRenderTarget() refuses until `makesRenderTargets` is set. While a target is bound its size is the output's, as with a backend, and each
     * call names it.
     *
     * An allocation test calls ClearCalls() between frames: it keeps the storage of the calls, so from the second equal frame on the recorder
     * allocates nothing and the test counts only the code it measures. `calls.clear()` gives the geometry storage up.
     */
    class RecordingRenderer : public IRenderer {
    public:
        bool Initialize(IMainWindow&) override {
            return true;
        }
        void Destroy() override {
            DiscardBatch();
        }
        void BeginFrame(const Color&) override {
            Flush();
        }
        void EndFrame() override {
            Flush();
        }
        void Clear(const Color&) override {
            Flush();
        }
        void Present() override {
            Flush();
        }
        void WaitIdle() override {
            ++waitIdleCalls;
        }

        using IRenderer::CreateTexture;
        IntrusivePtr<ITexture> CreateTexture(const uint8_t* rgba, uint32_t width, uint32_t height, TextureMips mips) override {
            return RecordTexture(rgba, width, height, mips, TexelContent::Color);
        }
        IntrusivePtr<ITexture> CreateDataTexture(const uint8_t* rgba, uint32_t width, uint32_t height) override {
            return RecordTexture(rgba, width, height, TextureMips::Full(), TexelContent::Data);
        }

        /// A recorded texture of the levels as given, for an image that passes ValidateHdrImage(); none for another, like a backend
        IntrusivePtr<ITexture> CreateHdrTexture(const HdrImage& image) override {
            if (!ValidateHdrImage(image)) {
                return {};
            }
            ++texturesCreated;
            for (uint32_t level = 0; level < image.levelCount; ++level) {
                CountTextureUpload(HdrImageLevelSide(image.width, level), HdrImageLevelSide(image.height, level), kHdrImageTexelBytes);
            }
            return New<RecordedHdrTexture>(image, _live);
        }

        using ImageDecoder = MoveOnlyFunction<std::expected<PixelBuffer, String>(Span<const uint8_t>, uint32_t)>;

        /// What DecodeImage() answers with; without one it is the refusal of a renderer that decodes nothing
        void SetImageDecoder(ImageDecoder decoder) {
            _imageDecoder = std::move(decoder);
        }
        std::expected<PixelBuffer, String> DecodeImage(Span<const uint8_t> encoded, uint32_t maxSide) override {
            return _imageDecoder ? _imageDecoder(encoded, maxSide) : IRenderer::DecodeImage(encoded, maxSide);
        }

        /// What GetPoolImageDecoder() answers with: none unless a test gives one
        void SetPoolImageDecoder(ImageDecodeFunction decoder) {
            _poolImageDecoder = decoder;
        }
        ImageDecodeFunction GetPoolImageDecoder() const override {
            return _poolImageDecoder;
        }

        IntrusivePtr<IRenderTarget> CreateRenderTarget(uint32_t targetWidth, uint32_t targetHeight) override {
            if (!makesRenderTargets) {
                return {};
            }
            return New<RecordedRenderTarget>(targetWidth, targetHeight, ColorFormat::Output, true, _live, LiveKind::RenderTarget);
        }
        /// A target of @p format when the device set by SetGpuDevice() supports it, else null (a renderer without a device makes none)
        IntrusivePtr<IRenderTarget> CreateColorTarget(uint32_t width, uint32_t height, ColorFormat format) override {
            if (_gpuDevice == nullptr || width == 0 || height == 0 || !_gpuDevice->SupportsColorFormat(format) || colorTargetsMade >= colorTargetLimit) {
                return {};
            }
            ++colorTargetsMade;
            return New<RecordedRenderTarget>(width, height, format, false, _live);
        }
        void SetRenderTarget(IRenderTarget* target) override {
            Flush();
            _boundTarget = target;
        }
        void UnsetRenderTarget() override {
            Flush();
            _boundTarget = nullptr;
        }

        [[nodiscard]] bool CanDrawMaterials() const override {
            return canDrawMaterials;
        }

        float GetOutputWidth() const override {
            return _boundTarget ? static_cast<float>(_boundTarget->GetWidth()) : width;
        }
        float GetOutputHeight() const override {
            return _boundTarget ? static_cast<float>(_boundTarget->GetHeight()) : height;
        }

        /// Makes GetGpuDevice() answer with @p device (a RecordingGpuDevice), so the 3D renderer has a renderer to ask; none by default, like the SDL renderer
        void SetGpuDevice(IntrusivePtr<IGpuDevice> device) {
            _gpuDevice = std::move(device);
        }
        IGpuDevice* GetGpuDevice() override {
            return _gpuDevice.Get();
        }
        String GetNoGpuDeviceReason() const override {
            return String("the recording renderer has no GPU device set");
        }

        /// The textures and targets made here that still exist
        [[nodiscard]] const LiveCounts& GetLive() const {
            return *_live;
        }

        void ClearCalls() {
            // Last call first: the spare lists are taken from the back, so each draw of an equal frame gets the list that already fits it
            for (size_t i = calls.size(); i > 0; --i) {
                DrawCall& call = calls[i - 1];
                if (call.kind == DrawKind::Geometry || call.kind == DrawKind::Batch) {
                    call.vertices.clear();
                    call.data.clear();
                    call.indices.clear();
                    _spareGeometry.push_back(GeometryStorage{std::move(call.vertices), std::move(call.data), std::move(call.indices)});
                }
            }
            calls.clear();
        }

        float width = 800.0f;  ///< of the back buffer, as `height`
        float height = 600.0f;
        bool makesRenderTargets = false;
        bool canDrawMaterials = false;
        Vector<DrawCall> calls;
        uint32_t texturesCreated = 0;
        uint32_t colorTargetsMade = 0;  ///< CreateColorTarget() calls that gave a target
        /// CreateColorTarget() gives no target once colorTargetsMade has reached this: a test of a renderer that runs out of memory sets it
        uint32_t colorTargetLimit = std::numeric_limits<uint32_t>::max();
        uint32_t waitIdleCalls = 0;

    protected:
        void SubmitBatch(const RenderBatch& batch) override {
            DrawCall call = MakeGeometryCall(DrawKind::Batch, batch);
            call.quads = batch.quads;
            CountGeometryUpload(GeometryBytes(call));
            calls.push_back(std::move(call));
        }

        /// An upright quad is recorded as the rect or the texture draw it is, any texture included; a turned or mirrored one, and one with a sprite
        /// material, as geometry
        void DrawQuadNow(const RenderQuad& quad) override {
            if (quad.IsTransformed() || GetDrawMaterial().resource != nullptr) {
                if (const Optional<Array<Vec2, 4>> uvs = quad.MakeUvs()) {
                    StartBatch(_turned, quad.texture);
                    _turned.AddQuad(quad.MakeCorners(), *uvs, quad.color, GetDrawMaterial().values);
                    DrawGeometryNow(_turned);
                    _turned.Reset();
                }
                return;
            }
            DrawCall call;
            call.kind = quad.texture ? DrawKind::Texture : DrawKind::Rect;
            call.rect = quad.destination;
            call.color = quad.color;
            call.texture = quad.texture;
            if (quad.source) {
                call.source = *quad.source;
            }
            call.clip = GetClipRect();
            call.blend = GetBlendMode();
            call.target = _boundTarget;
            calls.push_back(call);
            CountDraw(quad.texture, kQuadTriangles);
        }

        /// Any texture is recorded, one this renderer did not make too
        void DrawGeometryNow(const RenderBatch& draw) override {
            DrawCall call = MakeGeometryCall(DrawKind::Geometry, draw);
            CountGeometryUpload(GeometryBytes(call));
            calls.push_back(std::move(call));
            CountDraw(draw.texture.Get(), draw.indices.size() / kIndicesPerTriangle);
        }

        /// Like a backend: only a texture this renderer made can be drawn
        [[nodiscard]] bool CanDrawTexture(const ITexture& texture) const override {
            return dynamic_cast<const RecordedTexture*>(&texture) != nullptr || dynamic_cast<const RecordedHdrTexture*>(&texture) != nullptr;
        }

    private:
        static uint64_t GeometryBytes(const DrawCall& call) {
            return call.vertices.size() * sizeof(GeometryVertex) + call.data.size() * sizeof(SpriteVertexData) + call.indices.size() * sizeof(int);
        }

        /// A call of the vertices of @p batch, with storage of an earlier frame when there is some
        DrawCall MakeGeometryCall(DrawKind kind, const RenderBatch& batch) {
            DrawCall call;
            if (!_spareGeometry.empty()) {
                call.vertices = std::move(_spareGeometry.back().vertices);
                call.data = std::move(_spareGeometry.back().data);
                call.indices = std::move(_spareGeometry.back().indices);
                _spareGeometry.pop_back();
            }
            call.kind = kind;
            call.target = _boundTarget;
            call.texture = batch.texture.Get();
            call.clip = GetClipRect();
            call.blend = batch.blend;
            call.material = batch.material.Get();
            call.data.assign(batch.data.begin(), batch.data.end());
            call.vertices.assign(batch.vertices.begin(), batch.vertices.end());
            call.indices.assign(batch.indices.begin(), batch.indices.end());
            call.color = call.vertices[0].color;
            float left = call.vertices[0].x;
            float top = call.vertices[0].y;
            float right = left;
            float bottom = top;
            for (const GeometryVertex& vertex : call.vertices) {
                left = std::min(left, vertex.x);
                top = std::min(top, vertex.y);
                right = std::max(right, vertex.x);
                bottom = std::max(bottom, vertex.y);
            }
            call.rect = Rect{left, top, right - left, bottom - top};
            return call;
        }

        struct GeometryStorage {
            Vector<GeometryVertex> vertices;
            Vector<SpriteVertexData> data;
            Vector<int> indices;
        };

        IntrusivePtr<ITexture> RecordTexture(const uint8_t* rgba, uint32_t width, uint32_t height, TextureMips mips, TexelContent content) {
            if (!rgba || width == 0 || height == 0) {
                return {};
            }
            ++texturesCreated;
            CountTextureUpload(width, height);
            return New<RecordedTexture>(Vector<uint8_t>(rgba, rgba + static_cast<size_t>(width) * height * 4), width, height, mips, content, _live);
        }

        IntrusivePtr<LiveCounts> _live = New<LiveCounts>();
        const IRenderTarget* _boundTarget = nullptr;
        IntrusivePtr<IGpuDevice> _gpuDevice;
        ImageDecoder _imageDecoder;
        ImageDecodeFunction _poolImageDecoder = nullptr;
        Vector<GeometryStorage> _spareGeometry;
        RenderBatch _turned;  // the quad of a turned or mirrored draw made at once
    };

    /// A recorder that asks for what the SDL software renderer does
    class ReducedRecorder : public RecordingRenderer {
    public:
        [[nodiscard]] GeometryDetail GetGeometryDetail() const override {
            return GeometryDetail::Reduced;
        }
    };

    /// An opaque white texture of @p width by @p height made by @p renderer
    inline IntrusivePtr<ITexture> MakeTexture(RecordingRenderer& renderer, uint32_t width = 1, uint32_t height = 1) {
        constexpr uint8_t kWhite = 255;
        constexpr size_t kBytesPerPixel = 4;
        const Vector<uint8_t> pixels(static_cast<size_t>(width) * height * kBytesPerPixel, kWhite);
        return renderer.CreateTexture(pixels.data(), width, height);
    }

}  // namespace BECore::Tests
