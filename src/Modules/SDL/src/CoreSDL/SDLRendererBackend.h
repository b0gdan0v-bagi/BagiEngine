#pragma once

#include <BECore/Renderer/IRenderer.h>
#include <BECore/Renderer/ITexture.h>
#include <Events/SDLEvents.h>

struct SDL_Renderer;
struct SDL_Texture;
struct ImDrawData;

namespace BECore {

    class SDLRenderTarget;
    class SDLTexture;

    class SDLRendererBackend : public IRenderer {
        BE_CLASS(SDLRendererBackend)
    public:
        SDLRendererBackend() = default;
        ~SDLRendererBackend() override;

        bool Initialize(IMainWindow& window) override;
        void SetUncapped(bool uncapped) override {
            _uncapped = uncapped;
        }
        /// A back buffer capture asked during the skipped frame brings the frame back while nothing of it is dropped yet; after that it waits for the next one
        void SetPictureSkipped(bool skipped) override;
        void Destroy() override;
        void BeginFrame(const Color& clearColor) override;
        void EndFrame() override;
        /// Outside a frame fills the current target at once; inside one (BeginFrame() to the present) only names the colour. Remembers @p color for the next SetRenderTarget(), which clears its target
        /// with it and goes back to opaque black (as Vulkan does)
        void Clear(const Color& color) override;
        void Present() override;
        using IRenderer::CreateTexture;
        IntrusivePtr<ITexture> CreateTexture(const uint8_t* rgba, uint32_t width, uint32_t height, TextureMips mips) override;

        /// A RGBA target texture; empty for a zero side or when SDL refuses it. It may outlive the renderer, which releases its texture in Destroy()
        IntrusivePtr<IRenderTarget> CreateRenderTarget(uint32_t width, uint32_t height) override;
        /// Redirects every draw into @p target and clears it with the colour of the last Clear(). A target of another backend, or one whose renderer is gone, keeps the back buffer (logged once)
        void SetRenderTarget(IRenderTarget* target) override;
        void UnsetRenderTarget() override;

        /// The SDL 2D renderer has no GPU device (GetGpuDevice() stays null): no depth buffer and no shaders, so no 3D
        String GetNoGpuDeviceReason() const override;

        float GetOutputWidth() const override;
        float GetOutputHeight() const override;

        /// Reduced when SDL made its software renderer (the headless game, and a window where no GPU driver came up), Full for a GPU driver
        [[nodiscard]] GeometryDetail GetGeometryDetail() const override;

        /// Serves the request just before the next SDL_RenderPresent with SDL_RenderReadPixels
        void RequestCapture(CaptureCallback callback) override;
        /// Served at the same point, with the target bound for the read
        void RequestTargetCapture(IntrusivePtr<IRenderTarget> target, CaptureCallback callback) override;

        SDL_Renderer* GetSDLRenderer() const {
            return _renderer;
        }

        /// Draws ImGui's frame over what is drawn so far, at the frame's framebuffer scale. Needs ImGui's SDL renderer backend set up on this renderer
        void DrawImGui(ImDrawData& data);

        /// On SDL's software renderer only the draws that a capture test proved byte-equal to their immediate form are batched (true, the default):
        /// a rect on whole output pixels that is opaque or additive or multiplied, and a transformed rect, which is geometry either way. Textured quads
        /// are not (the triangle path shifts their texels, `.claude/rules/rendering-module.md`, "Software rasterizer"), nor is DrawGeometry(), of
        /// which no class is proved. False batches every draw, so a test can compare the two images. A GPU driver batches everything whatever this says.
        void SetBatchOnlyExactDraws(bool exactOnly) {
            _batchOnlyExact = exactOnly;
        }
        [[nodiscard]] bool IsBatchOnlyExactDraws() const {
            return _batchOnlyExact;
        }

    protected:
        /// Hands the clip rect to SDL
        void OnClipRectChanged() override;

        /// One submission for the whole batch (but one per run of equal mip level)
        void SubmitBatch(const RenderBatch& batch) override;

        /// While there is a renderer
        [[nodiscard]] bool PrepareDraw() override {
            return _renderer != nullptr;
        }

        /// Only an SDLTexture with a live handle
        [[nodiscard]] bool CanDrawTexture(const ITexture& texture) const override;

        /// The gate of SetBatchOnlyExactDraws(). A new class of quad is proved equal to its immediate form with `DifferingPixels()`
        /// (tests/BECore/SDLCaptureTest.cpp) before this lets it through
        [[nodiscard]] bool MayGather(const RenderQuad& quad) const override;

        /// Geometry is gathered only where everything is: no class of it was proved exact on the software renderer
        [[nodiscard]] bool MayGatherGeometry() const override {
            return BatchesEverything();
        }

        /// SDL's own calls (SDL_RenderFillRect, SDL_RenderTexture, SDL_RenderTextureRotated), which are exact where the triangle path of the
        /// software renderer is not; SDL has no turned fill, so that one is geometry
        void DrawQuadNow(const RenderQuad& quad) override;

        /// As SubmitBatch(), counted only when SDL took it
        void DrawGeometryNow(const RenderBatch& draw) override;

    private:
        friend class SDLRenderTarget;

        void OnTargetDestroyed(SDLRenderTarget& target);
        void ReleaseTargets();
        /// Sequences a device reset: DeviceResetEvent (the listeners drop their handles), the backend's own remake, DeviceRestoredEvent
        void OnRenderDeviceReset(const SDLEvents::RenderDeviceResetEvent& event);
        /// Destroys every handle the backend and its caches hold and makes the file textures, the render targets and ImGui's objects again
        void RemakeTextures();
        /// A target texture of @p width x @p height with the modes ImGui draws it with; null (logged) when SDL refuses
        SDL_Texture* MakeTargetTexture(uint32_t width, uint32_t height);
        void OnRenderPresent();
        void PresentFrame();
        /// Whether pixels put down now would land on a back buffer nobody looks at
        [[nodiscard]] bool IsBackBufferSkipped() const {
            return _pictureSkipped && !_currentTarget;
        }
        /// Asked right at the SDL call of every draw: false drops it, and the frame is not whole from then on
        [[nodiscard]] bool Rasterises();
        /// SDL_RenderClear of what is bound, past the clip
        void FillOutput(const Color& color);
        void ServeCapture();
        /// The pixels of @p target, which must be one of this renderer; the back buffer is bound again on return
        CaptureResult ReadTargetPixels(const IRenderTarget& target);

        /// Fills the scratch arrays from the vertices of @p batch and queues them: one SDL_RenderGeometryRaw, or one per run of equal mip level
        /// of its texture; false when there is no renderer, the texture is not ours or SDL refused
        bool QueueGeometry(const RenderBatch& batch);
        /// Queues the triangles of @p indices over the scratch arrays, in order, each run of equal level from that level's texture
        bool RenderByLevel(const SDLTexture& texture, Span<const GeometryVertex> vertices, Span<const int> indices, BlendMode blend);
        /// A part of a draw from level @p level of @p texture: SDL reads every vertex it is handed on each call, so it gets only the span of those @p indices name
        bool RenderRun(const SDLTexture* texture, uint32_t level, Span<const int> indices, BlendMode blend);
        /// One SDL_RenderGeometryRaw over @p vertexCount vertices of the scratch arrays from @p firstVertex on, which @p indices count from, with level @p level of @p texture (null: the vertex colors
        /// alone)
        bool RenderTriangles(const SDLTexture* texture, uint32_t level, size_t firstVertex, size_t vertexCount, Span<const int> indices, BlendMode blend);

        bool _uncapped = false;  // SetUncapped(): vsync stays off
        bool _software = false;  // SDL's own software renderer: every blended triangle costs a surface and a blit
        bool _batchOnlyExact = true;
        bool _pictureSkipped = false;  // SetPictureSkipped(), until the present
        bool _drawDropped = false;     // a draw of the skipped frame is lost, so a capture cannot be served from it
        static constexpr Color kOpaqueBlack{0, 0, 0, 255};
        Color _frameColor = kOpaqueBlack;

        /// Whether a draw that the renderer batches only where it is exact may be appended: always on a GPU driver
        [[nodiscard]] bool BatchesEverything() const {
            return !_software || !_batchOnlyExact;
        }
        /// Whether an upright untextured quad may be appended under the gate above
        [[nodiscard]] bool BatchesRect(const RenderQuad& quad) const;

        // Scratch of QueueGeometry(): the vertices in the planar layout SDL_RenderGeometryRaw takes and the indices of a run, kept between calls so a draw does not allocate
        Vector<float> _geometryPositions;
        Vector<float> _geometryColors;
        Vector<float> _geometryTexCoords;
        Vector<int> _geometryRunIndices;

        void OnImGuiInit();
        void OnImGuiShutdown();
        void OnImGuiNewFrame();
        void OnImGuiRender();

        SDL_Renderer* _renderer = nullptr;
        PendingCapture _capture;
        Vector<SDLRenderTarget*> _targets;  // the live targets, not owned
        SDLRenderTarget* _currentTarget = nullptr;
        Color _nextTargetClear = kOpaqueBlack;  // of a target pass that no Clear() named
        bool _frameOpen = false;                // between BeginFrame() and the present: Clear() then only names the colour of the next target
        bool _foreignTargetWarned = false;
    };

}  // namespace BECore
