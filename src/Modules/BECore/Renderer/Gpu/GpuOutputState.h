#pragma once

#include <BECore/Math/Color.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Renderer/IRenderTarget.h>
#include <BECore/Renderer/IRenderer.h>
#include <BECore/Types/Types.h>

namespace BECore {

    /**
     * @brief The rules of the target, clear and capture calls of IRenderer for a backend with a GPU device: the colors of BeginFrame() and
     * Clear(), the bound target, the refusals of SetRenderTarget() and of a capture, what is said once, and the pending capture.
     *
     * The native calls stay with the backend, and so does what only it knows: whether a target is a live one of its own (it passes null for one
     * that is not), whether a frame is open and whether the GPU device records a pass. Main thread only.
     */
    class GpuOutputState {
    public:
        /// Why a frame cannot answer the capture of a target
        static constexpr StringView kUnwrittenTarget = "nothing has drawn into the render target";
        /// What a capture still pending at Reset() is answered with, for a backend that holds captures of its own too
        static constexpr StringView kDestroyed = "the renderer was destroyed before the capture was taken";

        /// @p backend starts each line of the log, a literal
        explicit GpuOutputState(StringView backend) : _backend(backend) {}

        /// BeginFrame()
        void SetFrameColor(const Color& color) {
            _frameColor = color;
        }
        [[nodiscard]] const Color& GetFrameColor() const {
            return _frameColor;
        }
        /// Clear(): the color of the next BindTarget()
        void SetClearColor(const Color& color) {
            _clearColor = color;
        }
        /// IRenderer::GetOutputClearColor()
        [[nodiscard]] Color GetOutputColor() const {
            return _target ? _boundColor : _frameColor;
        }

        /// The target from a BindTarget() that took it to UnbindTarget(), else null
        [[nodiscard]] IRenderTarget* GetTarget() const {
            return _target.Get();
        }
        /// SetRenderTarget(). The color of the Clear() is used up whatever becomes of the call. An answer means @p target is bound from now on:
        /// the backend ends the pass it has open and clears the target with that color. Without one nothing has changed, silently without an
        /// open frame and with a log line otherwise
        [[nodiscard]] Optional<Color> BindTarget(IRenderTarget* target, bool frameOpen, bool gpuPassOpen);
        /// UnsetRenderTarget()
        void UnbindTarget(bool gpuPassOpen);
        /// For the present: true (logged once) when a target is still bound, which the backend then unsets
        [[nodiscard]] bool IsTargetLeftBound();
        /// A 2D draw came inside a pass of the GPU device and is dropped
        void ReportDrawInGpuPass();

        /// RequestCapture(). @p refusal says why the back buffer cannot be captured, empty when it can. True when the pending request is not the
        /// one it was
        bool RequestCapture(CaptureCallback callback, StringView refusal);
        /// RequestTargetCapture(). @p target is null when it is no live target of the backend. True as for RequestCapture()
        bool RequestTargetCapture(IntrusivePtr<IRenderTarget> target, CaptureCallback callback);
        /// Nothing is drawn any more: answers the pending request with @p reason, a literal, and refuses later ones with it. The callback may
        /// call the renderer, so call this where that is safe
        void LoseDevice(StringView reason);
        /// The device is there again after LoseDevice(), as a GL context that a later reset has set up: requests are taken again
        void RestoreDevice() {
            _lostReason = {};
        }
        /// The UI that showed a target is shut down, so nobody waits for its picture. True when a capture of a target was pending
        bool EndTargetCapture();
        /// The request a frame has to answer; new ones come in through the methods above
        [[nodiscard]] PendingCapture& GetCapture() {
            return _capture;
        }

        /// Destroy(), while the device is there: lets go of the targets. The pending request keeps its callback for Reset()
        void ReleaseTargets();
        /// Last of Destroy(): as new, and then answers the pending capture
        void Reset();

    private:
        static constexpr Color kOpaqueBlack{0, 0, 0, 255};

        // Logs once, until Reset(), what a caller that makes the mistake does every frame
        void SayOnce(bool& said, StringView what) const;

        StringView _backend;
        Color _frameColor = kOpaqueBlack;
        // Of a Clear() no BindTarget() has taken yet, and of the one the bound target was taken with
        Color _clearColor = kOpaqueBlack;
        Color _boundColor = kOpaqueBlack;
        IntrusivePtr<IRenderTarget> _target;
        PendingCapture _capture;
        StringView _lostReason;  // empty while the device is there
        bool _saidDrawInGpuPass = false;
        bool _saidBindInGpuPass = false;
        bool _saidUnbindInGpuPass = false;
        bool _saidBoundAtPresent = false;
    };

}  // namespace BECore
