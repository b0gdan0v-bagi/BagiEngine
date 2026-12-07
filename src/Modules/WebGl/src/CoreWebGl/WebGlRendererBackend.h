#pragma once

#include <BECore/Math/Vec4.h>
#include <BECore/Renderer/IRenderTarget.h>
#include <BECore/Renderer/IRenderer.h>
#include <BECore/Renderer/ITexture.h>
#include <BECore/Types/Types.h>
#include <cstdint>

struct SDL_GLContextState;
struct SDL_Window;

namespace BECore {

    /**
     * IRenderer on WebGL 2 (OpenGL ES 3.0), in the browser. In a window or without one it draws into a back buffer of its own, which
     * RequestCapture() reads back; with a window Present() also draws it into the canvas. A frame is BeginFrame() .. Present(). One backend
     * at a time: a page has one canvas and so one context. Main thread only.
     */
    class WebGlRendererBackend : public IRenderer {
        BE_CLASS(WebGlRendererBackend)

    public:
        WebGlRendererBackend() = default;
        ~WebGlRendererBackend() override = default;

        /// Starts in @p window, an SDLMainWindow that is not headless; the back buffer follows the window's size in pixels. The frames are
        /// presented and the backend is destroyed by the application's events
        bool Initialize(IMainWindow& window) override;
        void SetUncapped(bool uncapped) override {
            _uncapped = uncapped;
        }
        /// Starts the backend with a back buffer of @p width x @p height pixels that nothing shows, on a window of its own, and the SDL video
        /// system when nothing has. A failed start leaves nothing behind; after Destroy() the backend can start again.
        [[nodiscard]] bool InitializeOffscreen(uint32_t width, uint32_t height);
        /// Deletes every GL object the backend made and gives the context back. A frame still open is dropped
        void Destroy() override;

        void BeginFrame(const Color& clearColor) override;
        void EndFrame() override;
        /// The colour the next SetRenderTarget() clears its target with. It never fills the back buffer
        void Clear(const Color& color) override;
        void Present() override;
        void RequestCapture(CaptureCallback callback) override;

        using IRenderer::CreateTexture;
        [[nodiscard]] IntrusivePtr<ITexture> CreateTexture(const uint8_t* rgba, uint32_t width, uint32_t height, TextureMips mips) override;
        [[nodiscard]] IntrusivePtr<IRenderTarget> CreateRenderTarget(uint32_t width, uint32_t height) override;
        void SetRenderTarget(IRenderTarget* target) override;
        void UnsetRenderTarget() override;

        float GetOutputWidth() const override {
            return static_cast<float>(_width);
        }
        float GetOutputHeight() const override {
            return static_cast<float>(_height);
        }

    protected:
        void SubmitBatch(const RenderBatch& batch) override;

    private:
        // Takes a reference on the SDL video system, starting it when nothing has
        bool StartVideo();
        // Makes the context of @p window current and puts into it every state the backend relies on
        bool CreateContext(SDL_Window& window);
        // What every start makes after its context
        bool CreateFrameResources(uint32_t width, uint32_t height);
        // Replaces the back buffer; a failure keeps the old one
        bool CreateBackBuffer(uint32_t width, uint32_t height);
        void ReleaseBackBuffer();
        bool CreatePresentPass();
        // Gives the back buffer the window's size. False for a frame that records nothing
        [[nodiscard]] bool FollowWindow();
        // Draws the back buffer into the canvas
        void DrawToCanvas();
        [[nodiscard]] CaptureResult ReadCapture() const;
        void AnswerCapture(CaptureResult result);

        SDL_GLContextState* _context = nullptr;
        // The window of Initialize(), null for an offscreen start
        SDL_Window* _window = nullptr;
        // The window an offscreen start made for its context, which this backend owns
        SDL_Window* _offscreenWindow = nullptr;
        // The back buffer: an sRGB texture, so blending is linear as on the other GPU backends, and its framebuffer
        uint32_t _backBufferTexture = 0;
        uint32_t _backBufferFramebuffer = 0;
        uint32_t _presentProgram = 0;
        // Without attributes: the present pass makes its triangle in the vertex shader
        uint32_t _presentVertexArray = 0;
        uint32_t _width = 0;
        uint32_t _height = 0;
        // The colour of BeginFrame(), linear: the back buffer encodes on write
        Vec4 _frameClearColor;
        // The colour of a Clear() that no SetRenderTarget() has taken yet, linear
        Optional<Vec4> _targetClearColor;
        // Between BeginFrame() and Present()
        bool _inFrame = false;
        bool _holdsVideo = false;
        bool _uncapped = false;
        // The capture request not yet served
        CaptureCallback _captureCallback;
    };

}  // namespace BECore
