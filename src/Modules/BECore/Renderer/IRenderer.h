#pragma once

#include <BECore/Math/Color.h>
#include <BECore/Math/Vec4.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/RefCounted/RefCounted.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Renderer/BlendMode.h>
#include <BECore/Renderer/DrawTransform.h>
#include <BECore/Renderer/GeometryDetail.h>
#include <BECore/Renderer/GeometryVertex.h>
#include <BECore/Renderer/IRenderTarget.h>
#include <BECore/Renderer/RenderBatch.h>
#include <BECore/Renderer/RenderCounters.h>
#include <BECore/Renderer/RenderQuad.h>
#include <BECore/Renderer/TextureMips.h>
#include <BECore/Renderer/ViewTransform.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/MoveOnlyFunction.h>
#include <Events/SubscriptionHolder.h>
#include <cstdint>
#include <expected>

namespace BECore {

    class IDeserializer;
    class IGpuDevice;
    class IMainWindow;
    class ITexture;
    class MaterialResource;
    struct HdrImage;

    /// An image of the output: RGBA8 (red first), the rows packed one after another from the top, so `rgba.size()` is `width * height * 4`
    struct PixelBuffer {
        uint32_t width = 0;
        uint32_t height = 0;
        Vector<uint8_t> rgba;
    };

    /// IRenderer::DecodeImage() without the renderer
    using ImageDecodeFunction = std::expected<PixelBuffer, String> (*)(Span<const uint8_t> encoded, uint32_t maxSide);

    /// The image, or why it could not be taken
    using CaptureResult = std::expected<PixelBuffer, String>;
    using CaptureCallback = MoveOnlyFunction<void(CaptureResult)>;

    /// The one capture request a backend holds until a frame answers it, of either kind (IRenderer::RequestCapture(), RequestTargetCapture())
    struct PendingCapture {
        CaptureCallback callback;
        IntrusivePtr<IRenderTarget> target;  // null: the back buffer. Held only together with a callback

        /// Takes a new request in place of the held one, whose callback is then answered with an error
        void Replace(CaptureCallback newCallback, IntrusivePtr<IRenderTarget> newTarget);
        /// Answers the held request, if any, and holds nothing. The target is released before the callback runs, which may destroy the
        /// renderer
        void Answer(CaptureResult result);
    };

    /// The sprite material draws are made with and the values of the one sprite (IRenderer::SetDrawMaterial())
    struct DrawMaterial {
        MaterialResource* resource = nullptr;  ///< borrowed for as long as it is the draw material; null: the draws are plain
        Vec4 values;
    };

    class IRenderer : public RefCounted, public SubscriptionHolder {
        BE_CLASS(IRenderer, FACTORY_BASE)
    public:
        IRenderer();
        ~IRenderer() override = default;

        // Tells one renderer from another for as long as the process runs, even when a later one is allocated at the
        // address of an earlier one. Whoever keeps GPU objects of a renderer (the glyph atlases) remembers it.
        [[nodiscard]] uint64_t GetId() const {
            return _id;
        }

        // Blocks until the GPU has finished everything that was submitted, which leaves out a frame still being recorded.
        // A texture or a render target needs no wait before its release: the backend keeps its GPU objects until the GPU
        // is done with them. The default does nothing (the SDL renderer has no frames in flight).
        virtual void WaitIdle() {}

        // The GPU interface (Renderer/Gpu/IGpuDevice.h), or null: the SDL 2D renderer has none. Owned by the renderer, valid until Destroy().
        // A 3D caller goes through RequireGpuDevice(). Not BE_FUNCTION (a raw pointer the control API does not know).
        [[nodiscard]] virtual IGpuDevice* GetGpuDevice() {
            return nullptr;
        }

        // Why GetGpuDevice() is null, for the log line of a caller that wanted 3D
        [[nodiscard]] virtual String GetNoGpuDeviceReason() const;

        // Whether FrameStats::gpuMs gets values from this renderer on this device. A reader of the statistics says "not measured" where it
        // is false, so that no value is not taken for a GPU that costs nothing. Not BE_FUNCTION (an engine query, not a control API call).
        [[nodiscard]] virtual bool MeasuresGpuTime() const {
            return false;
        }

        // How much detail generated geometry (the shadows and glows of UIBoxMesh) should have: Reduced where each blended triangle costs a surface
        // and a blit (the SDL software renderer). Not BE_FUNCTION (an engine query, not a control API call).
        [[nodiscard]] virtual GeometryDetail GetGeometryDetail() const {
            return GeometryDetail::Full;
        }

        // Do not wait for the display when presenting (no vsync): benchmarks only. Called before Initialize(); the default does nothing
        // (a backend that has a present to pace implements it).
        virtual void SetUncapped(bool /*uncapped*/) {}

        // Nobody will look at the next frame's picture: the backend may leave the back buffer unrasterised and not present it. Called before
        // BeginFrame(), holds until that frame's present, and a pending back buffer capture wins over it. Only the pixels of the window are
        // left out: render targets, textures and the draw counters are as ever. A back buffer capture asked in a skipped frame after a draw was
        // dropped, or while a target is bound, is answered by the next frame. The default draws every frame. Not BE_FUNCTION: how a run
        // paints is the application's choice, not a control client's.
        virtual void SetPictureSkipped(bool /*skipped*/) {}

        BE_FUNCTION virtual bool Initialize(IMainWindow& window) = 0;
        BE_FUNCTION virtual void Destroy() = 0;
        // Starts the frame and names the colour the back buffer starts it with. The application calls it once per frame, before anything
        // draws into the back buffer; an offscreen target may be drawn first. The SDL renderer fills the back buffer at once, a GPU backend keeps
        // the colour for the pass of the back buffer that opens later.
        BE_FUNCTION virtual void BeginFrame(const Color& clearColor) = 0;
        BE_FUNCTION virtual void EndFrame() = 0;
        // Names the colour the next offscreen pass starts with, so call it before SetRenderTarget(). The next SetRenderTarget() uses the colour up
        // and the one after starts opaque black, so a clear made for an offscreen target does not tint the back buffer. The SDL renderer also
        // fills the back buffer at once, but only outside a frame (before BeginFrame() or after Present()): inside a frame the back buffer keeps
        // the colour of BeginFrame(). A GPU backend never fills it here.
        BE_FUNCTION virtual void Clear(const Color& color) = 0;
        BE_FUNCTION virtual void Present() = 0;
        // The draws are written once, here, for every backend: they check, apply the view transform and the opacity, and gather or hand over the
        // triangles. A backend implements only what the protected section asks of it.
        BE_FUNCTION void DrawFilledRect(float x, float y, float w, float h, const Color& color);
        // The texture multiplied by @p tint: white leaves it as it is, the alpha of the tint fades it, a color tints it.
        // Not BE_FUNCTION: the generated table takes `&IRenderer::DrawTexture`, which an overloaded name makes ambiguous.
        void DrawTexture(ITexture& texture, const Rect* srcRect, float dstX, float dstY, float dstW, float dstH, const Color& tint);

        // Draws the texture untinted
        void DrawTexture(ITexture& texture, const Rect* srcRect, float dstX, float dstY, float dstW, float dstH) {
            DrawTexture(texture, srcRect, dstX, dstY, dstW, dstH, kWhite);
        }

        // Draws indexed triangles (three indices per triangle), the primitive of a library that brings its own layout (RmlUi). @p texture is
        // optional: without one the vertex colors are the fill. Each position is moved by (@p translateX, @p translateY), then by the view
        // transform; the clip applies. An index past the vertices is logged and nothing is drawn.
        // Not BE_FUNCTION (spans).
        void DrawGeometry(ITexture* texture, Span<const GeometryVertex> vertices, Span<const int> indices, float translateX, float translateY);

        // Draws a rect rotated about @p transform's pivot (absolute, in the units of the call). An identity transform is DrawFilledRect().
        // Not BE_FUNCTION, like DrawTexture() and DrawGeometry().
        void DrawTransformedRect(float x, float y, float w, float h, const Color& color, const DrawTransform& transform);

        // Draws a texture like DrawTexture() but rotated about @p transform's pivot and mirrored by its flips. An identity transform is
        // DrawTexture(); otherwise a texture without size draws nothing.
        void DrawTransformedTexture(ITexture& texture, const Rect* srcRect, float dstX, float dstY, float dstW, float dstH, const Color& tint, const DrawTransform& transform);

        // Makes a texture from pixels in memory: RGBA8 (red first), straight alpha, rows packed from the top, so
        // @p rgba holds `width * height * 4` bytes. The pixels are copied. Empty when the size is zero or the backend fails.
        // Main thread only, like every GPU call (a loader running on a pool thread must not call it).
        // @p mips limits the levels of its mip chain (MipChain): a full chain costs about a third more memory, so a texture that is only
        // drawn 1:1 asks for TextureMips::None().
        [[nodiscard]] virtual IntrusivePtr<ITexture> CreateTexture(const uint8_t* rgba, uint32_t width, uint32_t height, TextureMips mips) = 0;

        // A texture with the whole chain. A backend that overrides the one above adds `using IRenderer::CreateTexture;`.
        [[nodiscard]] IntrusivePtr<ITexture> CreateTexture(const uint8_t* rgba, uint32_t width, uint32_t height) {
            return CreateTexture(rgba, width, height, TextureMips::Full());
        }

        // The pixels of a PNG or JPEG held in memory (a model's image), straight alpha; a side above @p maxSide is refused before the pixels
        // are allocated. Decoded by the renderer because BECore links no decoder: the default, for a renderer without one, is an error.
        [[nodiscard]] virtual std::expected<PixelBuffer, String> DecodeImage(Span<const uint8_t> encoded, uint32_t maxSide);

        // DecodeImage() for a pool thread: a function that reads nothing of the renderer, so it may run whatever becomes of this one. Null for a
        // renderer that decodes on no other thread.
        [[nodiscard]] virtual ImageDecodeFunction GetPoolImageDecoder() const {
            return nullptr;
        }

        // A texture whose bytes are numbers and not colours (a normal map): the layout of CreateTexture(), sampled as it is, with the whole
        // mip chain averaged as numbers (TexelContent::Data). Empty as there, and from the default: only a renderer with 3D reads such data.
        [[nodiscard]] virtual IntrusivePtr<ITexture> CreateDataTexture(const uint8_t* rgba, uint32_t width, uint32_t height);

        // A texture of half floats (RGBA16F, linear, never clamped: a value above 1 stays above 1 for a shader to read): an environment's
        // levels. Trilinear, clamp-to-edge unless a binding says otherwise, and exactly the levels of @p image (the renderer builds none).
        // The texels are copied. Empty for an image that fails ValidateHdrImage(), a side over the device's limit, a device that cannot
        // sample the format with linear filtering and a failed upload; empty from the default, which only a renderer with 3D overrides.
        // Main thread only, like every GPU call. GetPath() is TexturePaths::memory. Not BE_FUNCTION: an engine call, not a control API one.
        [[nodiscard]] virtual IntrusivePtr<ITexture> CreateHdrTexture(const HdrImage& image);

        // Offscreen target shown via ImGui::Image: SetRenderTarget() before drawing the content, UnsetRenderTarget() after. A target is bound at any
        // point of a frame, over another bound one or after draws into the back buffer, which keeps them. Logged and binding nothing: a null target
        // (the SDL renderer takes it for UnsetRenderTarget()), one that is no live target of this renderer, one of another colour format than Output,
        // and a call inside a pass of the GPU device. Without an open frame a GPU backend binds nothing.
        BE_FUNCTION virtual IntrusivePtr<IRenderTarget> CreateRenderTarget(uint32_t width, uint32_t height) = 0;
        // A target of @p format that a 3D pass draws into and a later pass samples (IGpuDevice::SetTargetTexture()); CreateRenderTarget() is
        // ColorFormat::Output. Null for a renderer without a GPU device, for a format its device lacks (IGpuDevice::SupportsColorFormat()) and for
        // a zero size; not shown in ImGui. ColorFormat::Output is the 8-bit sRGB target that the 3D post chain draws between its LDR passes.
        // A target of another format is no SetRenderTarget() target: every backend refuses it (the 2D pipelines have the output's format).
        // Not BE_FUNCTION: an engine call, not a control API one.
        [[nodiscard]] virtual IntrusivePtr<IRenderTarget> CreateColorTarget(uint32_t /*width*/, uint32_t /*height*/, ColorFormat /*format*/) {
            return {};
        }
        BE_FUNCTION virtual void SetRenderTarget(IRenderTarget* target) = 0;
        BE_FUNCTION virtual void UnsetRenderTarget() = 0;

        // The colour the output starts the frame with, under the 3D pass: the colour of BeginFrame() for the back buffer, the pending Clear()
        // colour of a bound target. Renderer3D clears a target of its own (HDR, upscale) to it when the caller's pass loads and does not clear, so a tonemapped scene and an untouched output agree on
        // the background. The default, for a renderer that does not keep it, is opaque black.
        [[nodiscard]] virtual Color GetOutputClearColor() const {
            return Color{0, 0, 0, 255};
        }

        // Size in pixels of the target being drawn into: the offscreen target between SetRenderTarget() and
        // UnsetRenderTarget(), else the back buffer once the renderer has started, also between frames. 0 before the start and after Destroy().
        virtual float GetOutputWidth() const = 0;
        virtual float GetOutputHeight() const = 0;

        // Asks for the image of the back buffer: the image is taken just before the frame being drawn is presented, and @p callback gets it once,
        // on the calling thread, from Present() or the RenderPresentEvent, not from here. A backend that reads its output back asynchronously
        // calls it frames later (GetMaxCaptureDelayFrames()). A new request replaces one not yet taken, whose callback gets an error; an empty
        // @p callback is never called and only drops the pending request. Once a lost device leaves a GPU backend drawing nothing, the pending
        // request is answered with an error and a new one at once. The default, for a backend that cannot read its output back, calls @p callback
        // at once with an error. In a skipped frame: SetPictureSkipped().
        virtual void RequestCapture(CaptureCallback callback);

        // RequestCapture() for @p target instead of the back buffer: @p callback gets the target as the frame being drawn leaves it, once, on the
        // calling thread, when RequestCapture() would, at the target's own size, alpha as the target holds it. The two share the one pending request: a newer
        // one of either kind answers the older one with an error. A null target, a target of another backend, one whose renderer is gone or one of
        // another colour format than Output is answered with an error at once and replaces nothing. A GPU backend answers with an error for a target nothing has drawn into. The
        // backend keeps @p target alive until the request is answered or dropped. The default, for a backend that cannot read a target back,
        // calls @p callback at once with an error.
        // Not BE_FUNCTION, like RequestCapture() (a callback).
        virtual void RequestTargetCapture(IntrusivePtr<IRenderTarget> target, CaptureCallback callback);

        // How many frames after the Present() that took its image a capture's callback can still come: 0 for a backend that calls it from
        // Present(). Whoever waits for a capture waits this long and no longer
        [[nodiscard]] virtual uint32_t GetMaxCaptureDelayFrames() const {
            return 0;
        }

        // How the draws combine with the target (BlendMode.h; Alpha by default). State of the interface, like the view transform. Whoever sets
        // another mode puts the previous one back (ScopedBlendMode), so no mode leaks into a later draw.
        void SetBlendMode(BlendMode mode) {
            _blendMode = mode;
        }
        [[nodiscard]] BlendMode GetBlendMode() const {
            return _blendMode;
        }

        // The sprite material of what is drawn next (Renderer/Material/CLAUDE.md, "A sprite shader"). State of the interface like the blend mode, so
        // whoever sets one puts the previous one back (ScopedDrawMaterial). It is kept only where it can be drawn, which is when CanDrawMaterials()
        // and its PrepareForSprite() say yes: otherwise there is none, and the draws are plain and batch as without one. The blend mode of a kept
        // material wins over GetBlendMode() when it is not Alpha.
        void SetDrawMaterial(const DrawMaterial& material) {
            // Every sprite sets one, most of them none: that case stays inline
            if (material.resource == nullptr) {
                _material = {};
                return;
            }
            KeepDrawMaterial(material);
        }
        [[nodiscard]] const DrawMaterial& GetDrawMaterial() const {
            return _material;
        }

        // Whether the backend draws sprite materials. The default does not: it is handed no batch with one
        [[nodiscard]] virtual bool CanDrawMaterials() const {
            return false;
        }

        // The opacity of what is drawn next, 0 to 1 (a NaN is 1, a value outside the range is cut to it). State of the interface like the blend
        // mode: every primitive multiplies its alpha by it, once, before it reaches the backend. It is a per-draw multiply, not a composite of a group, so overlapping draws
        // blend through each other. Whoever sets another value puts the previous one back (ScopedOpacity, which nests by multiplying).
        void SetOpacity(float opacity) {
            _opacity = ClampOpacity(opacity);
        }
        [[nodiscard]] float GetOpacity() const {
            return _opacity;
        }
        /// An opacity in the range the renderer keeps: 0 to 1, a NaN is 1
        [[nodiscard]] static constexpr float ClampOpacity(float opacity) {
            if (!(opacity == opacity)) {
                return 1.0f;
            }
            return opacity < 0.0f ? 0.0f : (opacity > 1.0f ? 1.0f : opacity);
        }

        // Maps the coordinates of the draws to output pixels. The scene sets it around its draw pass (Scene::Draw()).
        void SetViewTransform(const ViewTransform& transform) {
            _viewTransform = transform;
        }
        const ViewTransform& GetViewTransform() const {
            return _viewTransform;
        }

        // Clips the draws to a rect in output pixels (after the view transform, so a scene transform does not move it). Rects nest: the clip is
        // the intersection of every pushed rect, and the pop restores the one before. An unbalanced push leaks into the next frame.
        void PushClipRect(const Rect& rect);
        void PopClipRect();

        // The current clip in output pixels, or nothing when no rect is pushed. A rect that does not overlap the one before it leaves an
        // empty clip, which hides everything (IsClipEmpty()).
        [[nodiscard]] Optional<Rect> GetClipRect() const;
        [[nodiscard]] bool IsClipEmpty() const;
        [[nodiscard]] size_t GetClipDepth() const {
            return _clipStack.size();
        }

        // The draws counted since the last call, and a fresh start (once per frame, FrameStatsCollector). A backend counts where a primitive
        // really reaches the GPU, so a draw dropped by a clip or a missing texture is not counted, and a composed draw is counted once.
        RenderCounters TakeRenderCounters();
        [[nodiscard]] const RenderCounters& PeekRenderCounters() const {
            return _counters;
        }
        // While any pause is alive the draws are not counted and their submissions not timed (the profiler's own overlay,
        // ScopedRenderCountersPause). Both calls submit the open batch first, so a draw is counted inside the pause it was made in or outside
        // it, never half and half.
        void PauseCounters();
        void ResumeCounters();

        /// Counts @p width by @p height pixels of a texture as uploaded (RenderCounters::textureUploadBytes), unless the counters are
        /// paused: RGBA8 ones unless @p bytesPerPixel says another size (`kHdrImageTexelBytes` for half floats). A backend or its texture
        /// loader calls it for every mip level it filled, on the main thread like every GPU call.
        void CountTextureUpload(uint32_t width, uint32_t height, uint64_t bytesPerPixel = kTextureBytesPerPixel) {
            if (_countersPaused == 0) {
                _counters.textureUploadBytes += static_cast<uint64_t>(width) * height * bytesPerPixel;
            }
        }

        /// Counts the mesh instances a 3D renderer left out of the picture and of the shadow map (RenderCounters), unless the counters are paused
        void CountCulled(uint32_t instances, uint32_t shadowInstances) {
            if (_countersPaused == 0) {
                _counters.culledInstances += instances;
                _counters.culledShadowInstances += shadowInstances;
            }
        }

        /// Counts the instances of instance sets a 3D renderer drew into a picture (RenderCounters), unless the counters are paused
        void CountGrouped(uint32_t instances) {
            if (_countersPaused == 0) {
                _counters.groupedInstances += instances;
            }
        }

        /// Counts the local lights a 3D renderer gave a picture, those in view it left out and the instances it gave fewer than reach them
        /// (RenderCounters), unless the counters are paused
        void CountLights(uint32_t lights, uint32_t dropped, uint32_t limitedInstances) {
            if (_countersPaused == 0) {
                _counters.localLights += lights;
                _counters.droppedLights += dropped;
                _counters.lightLimitedInstances += limitedInstances;
            }
        }

        /// Whether draws are gathered into batches (off by default, a backend turns it on where its result is exact). Turning it off submits the
        /// open batch. The look of the output does not change, only the number of submissions (RenderCounters::drawCalls against primitives).
        void SetBatchingEnabled(bool enabled);
        [[nodiscard]] bool IsBatchingEnabled() const {
            return _batchingEnabled;
        }

        /// Submits the open batch, if any, so every draw made so far has reached the backend. The scene calls it at the end of its pass; the
        /// renderer calls it itself wherever the order or the state would otherwise be lost (a clip change, another texture or blend mode, a
        /// draw that is not batched, the frame and target boundaries of a backend, which calls it too). Outside a counters pause the backend's
        /// SubmitBatch() is timed as FrameStage::Submit of the open frame and the submission is counted under @p reason.
        void Flush(BatchBreak reason = BatchBreak::Boundary);

    protected:
        // Called after the clip changes (push or pop)
        virtual void OnClipRectChanged() {}

        // The minimum of a backend (.claude/rules/rendering-module.md, "The minimum of a backend"): SubmitBatch(), the textures, the targets, the
        // frame calls, the output size and the capture. The rest of this block is optional.

        /// Carries out one batch: its triangles, which are in output pixels, with its texture, its material and its blend mode (not GetBlendMode()),
        /// under the clip in effect (GetClipRect()), as one submission. The renderer has counted it; @p batch is emptied after the call
        virtual void SubmitBatch(const RenderBatch& batch) = 0;

        /// Whether a draw can reach the output now; false drops it, uncounted. Every draw asks it before anything else, so a backend that opens its
        /// pass lazily opens it here
        [[nodiscard]] virtual bool PrepareDraw() {
            return true;
        }

        /// Whether @p texture is one this backend can draw (made by it). Asked when a draw opens a batch for a texture, and by the default
        /// immediate forms; a draw of a texture that is refused is dropped, neither appended nor counted
        [[nodiscard]] virtual bool CanDrawTexture(const ITexture& /*texture*/) const {
            return true;
        }

        /// Whether @p quad may wait in a batch while batching is on. A refused one is drawn at once by DrawQuadNow(), after the open batch
        [[nodiscard]] virtual bool MayGather(const RenderQuad& /*quad*/) const {
            return true;
        }

        /// Whether a DrawGeometry() call may wait in a batch while batching is on; refused as by MayGather(), drawn by DrawGeometryNow()
        [[nodiscard]] virtual bool MayGatherGeometry() const {
            return true;
        }

        /// Draws one quad at once: batching is off, or MayGather() refused it. The default hands SubmitBatch() a batch of that quad and counts it.
        /// An override counts (CountDraw()) where the draw reaches the GPU
        virtual void DrawQuadNow(const RenderQuad& quad);

        /// Draws one DrawGeometry() call at once: @p draw holds its whole triangles, their indices checked. The default as for DrawQuadNow()
        virtual void DrawGeometryNow(const RenderBatch& draw);

        // A backend calls it once per primitive it submits itself in an immediate form: @p texture is null for an untextured draw
        void CountDraw(const ITexture* texture, uint64_t triangles) {
            CountPrimitive(triangles);
            CountSubmission(texture);
        }

        // A backend calls it once per instanced draw of its GPU device: one submission of @p instances primitives of @p triangles each
        void CountInstancedDraw(const ITexture* texture, uint64_t triangles, uint32_t instances) {
            if (_countersPaused > 0) {
                return;
            }
            _counters.primitives += instances;
            _counters.triangles += triangles * instances;
            CountSubmission(texture);
        }

        // One primitive was asked of the renderer: a primitive and its triangles, not a submission
        void CountPrimitive(uint64_t triangles) {
            if (_countersPaused > 0) {
                return;
            }
            ++_counters.primitives;
            _counters.triangles += triangles;
        }

        // One submission reached the backend: a draw call, and a texture switch when @p texture (null for an untextured one) is not the
        // textured one submitted before
        void CountSubmission(const ITexture* texture) {
            if (_countersPaused > 0) {
                return;
            }
            ++_counters.drawCalls;
            if (texture != nullptr && texture != _lastCountedTexture) {
                ++_counters.textureSwitches;
                _lastCountedTexture = texture;
            }
        }
        static constexpr uint64_t kQuadTriangles = 2;
        static constexpr size_t kIndicesPerTriangle = 3;

        /// A backend calls it with the vertex and index bytes it wrote or handed over for a draw that reached it
        void CountGeometryUpload(uint64_t bytes) {
            if (_countersPaused == 0) {
                _counters.geometryUploadBytes += bytes;
            }
        }

        /// Gives the empty @p batch the key of the draw at hand: @p texture, the draw material and the blend mode
        void StartBatch(RenderBatch& batch, ITexture* texture) const;

        /// Drops the open batch unsubmitted (the backend is being destroyed and its target is gone)
        void DiscardBatch() {
            _batch.Reset();
        }

    private:
        // Whether a draw goes on at all: the backend can take it and the clip leaves something
        [[nodiscard]] bool AcceptsDraws() {
            return PrepareDraw() && !IsClipEmpty();
        }
        // The call in output pixels, the opacity applied
        [[nodiscard]] RenderQuad MakeQuad(ITexture* texture, const Rect* srcRect, const Rect& rect, const Color& color, const DrawTransform& transform) const;
        // Gathers @p quad or draws it at once
        void DrawQuad(const RenderQuad& quad);
        void AppendQuad(const RenderQuad& quad);
        // The blend mode of the draw at hand: the draw material's when it is not Alpha, else GetBlendMode(). Asked for every quad
        [[nodiscard]] BlendMode GetDrawBlendMode() const {
            return _material.resource != nullptr ? GetMaterialBlendMode() : _blendMode;
        }
        // GetDrawBlendMode() while a draw material is set: requires a non-null resource
        [[nodiscard]] BlendMode GetMaterialBlendMode() const;
        // SetDrawMaterial() of a material, which requires a non-null resource: kept only where it can be drawn
        void KeepDrawMaterial(const DrawMaterial& material);
        // Makes the open batch one that takes @p vertexCount more vertices, @p quads quads of them, of @p texture under the draw material and the
        // blend mode in effect, submitting it first when it is not. False, with the batch as it was, for a texture the backend cannot draw
        [[nodiscard]] bool OpenBatch(ITexture* texture, size_t vertexCount, uint32_t quads);
        // Appends a DrawGeometry() call to @p batch: moved, mapped by the view transform and faded, the indices counted from its first vertex
        void AppendTriangles(RenderBatch& batch, Span<const GeometryVertex> vertices, Span<const int> triangles, float translateX, float translateY) const;

        /// The one place the opacity rule is written: @p color with its alpha times GetOpacity(), rounded; at opacity 1 the color comes back untouched
        [[nodiscard]] Color ApplyOpacity(const Color& color) const {
            if (_opacity >= 1.0f) {
                return color;
            }
            Color result = color;
            result.a = static_cast<unsigned char>(static_cast<float>(color.a) * _opacity + kOpacityRounding);
            return result;
        }

        static constexpr float kOpacityRounding = 0.5f;
        static constexpr uint64_t kTextureBytesPerPixel = 4;
        static constexpr Color kWhite{255, 255, 255, 255};

        uint64_t _id = 0;
        ViewTransform _viewTransform;
        BlendMode _blendMode = BlendMode::Alpha;
        DrawMaterial _material;
        float _opacity = 1.0f;
        // Each entry is already intersected with the one below it
        Vector<Rect> _clipStack;
        RenderCounters _counters;
        const ITexture* _lastCountedTexture = nullptr;  // compared only, never dereferenced
        int _countersPaused = 0;
        bool _batchingEnabled = false;
        RenderBatch _batch;      // a member so a steady frame reuses its storage
        RenderBatch _immediate;  // the one draw that is made at once, for the same reason
    };

    /// The GPU device of @p renderer, or the renderer's name and why it has none, for the caller to log once instead of drawing a blank screen
    [[nodiscard]] std::expected<IGpuDevice*, String> RequireGpuDevice(IRenderer& renderer);

    /// Logs that @p subject cannot draw in 3D because @p renderer has no GPU device: an Error, but Info behind a headless window, where a run
    /// has no device by design. The caller says it once.
    void LogNoGpuDevice(StringView subject, const IRenderer& renderer);

    /// Stops a renderer counting its draws for the length of a scope
    class ScopedRenderCountersPause {
    public:
        explicit ScopedRenderCountersPause(IRenderer& renderer) : _renderer(renderer) {
            _renderer.PauseCounters();
        }
        ~ScopedRenderCountersPause() {
            _renderer.ResumeCounters();
        }

        ScopedRenderCountersPause(const ScopedRenderCountersPause&) = delete;
        ScopedRenderCountersPause& operator=(const ScopedRenderCountersPause&) = delete;

    private:
        IRenderer& _renderer;
    };

    /// Sets a blend mode on a renderer for the length of a scope and puts the previous one back
    class ScopedBlendMode {
    public:
        ScopedBlendMode(IRenderer& renderer, BlendMode mode) : _renderer(renderer), _previous(renderer.GetBlendMode()) {
            _renderer.SetBlendMode(mode);
        }
        ~ScopedBlendMode() {
            _renderer.SetBlendMode(_previous);
        }

        ScopedBlendMode(const ScopedBlendMode&) = delete;
        ScopedBlendMode& operator=(const ScopedBlendMode&) = delete;

    private:
        IRenderer& _renderer;
        BlendMode _previous;
    };

    /// Sets a draw material on a renderer for the length of a scope and puts the previous one back; a null @p material draws the scope plain
    class ScopedDrawMaterial {
    public:
        ScopedDrawMaterial(IRenderer& renderer, MaterialResource* material, const Vec4& values = {}) : _renderer(renderer), _previous(renderer.GetDrawMaterial()) {
            _renderer.SetDrawMaterial({material, values});
        }
        ~ScopedDrawMaterial() {
            _renderer.SetDrawMaterial(_previous);
        }

        ScopedDrawMaterial(const ScopedDrawMaterial&) = delete;
        ScopedDrawMaterial& operator=(const ScopedDrawMaterial&) = delete;

    private:
        IRenderer& _renderer;
        DrawMaterial _previous;
    };

    /// Multiplies the opacity of a renderer by @p factor for the length of a scope and puts the previous value back, so a subtree inside a subtree
    /// draws with the product. A NaN factor is 1.
    class ScopedOpacity {
    public:
        ScopedOpacity(IRenderer& renderer, float factor) : _renderer(renderer), _previous(renderer.GetOpacity()) {
            _renderer.SetOpacity(_previous * IRenderer::ClampOpacity(factor));
        }
        ~ScopedOpacity() {
            _renderer.SetOpacity(_previous);
        }

        ScopedOpacity(const ScopedOpacity&) = delete;
        ScopedOpacity& operator=(const ScopedOpacity&) = delete;

    private:
        IRenderer& _renderer;
        float _previous;
    };

}  // namespace BECore
