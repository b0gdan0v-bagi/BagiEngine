#include "GpuOutputState.h"

#include <BECore/Logger/LogEvent.h>

namespace BECore {

    Optional<Color> GpuOutputState::BindTarget(IRenderTarget* target, bool frameOpen, bool gpuPassOpen) {
        // Used up also by a dropped call: it must not wait for a later binding of another target
        const Color color = std::exchange(_clearColor, kOpaqueBlack);
        if (!frameOpen) {
            return {};
        }
        if (gpuPassOpen) {
            SayOnce(_saidBindInGpuPass, "SetRenderTarget() inside a pass of the GPU device does nothing (end the pass first)");
            return {};
        }
        if (target == nullptr) {
            LOG_ERROR("{}: SetRenderTarget() got no render target of this backend", _backend);
            return {};
        }
        if (target->GetColorFormat() != ColorFormat::Output) {
            // The 2D pipelines are made for the back buffer's format, and a pass of another one cannot draw them
            LOG_ERROR("{}: SetRenderTarget() takes a target of CreateRenderTarget(), not one of another colour format; the call does nothing", _backend);
            return {};
        }
        _target = IntrusivePtr<IRenderTarget>(target);
        _boundColor = color;
        return color;
    }

    void GpuOutputState::UnbindTarget(bool gpuPassOpen) {
        if (_target && gpuPassOpen) {
            SayOnce(_saidUnbindInGpuPass, "UnsetRenderTarget() inside a pass of the GPU device (end the pass first); the target is unbound");
        }
        _target = {};
    }

    bool GpuOutputState::IsTargetLeftBound() {
        if (!_target) {
            return false;
        }
        SayOnce(_saidBoundAtPresent, "Present() found a render target still bound (SetRenderTarget() without UnsetRenderTarget()), it is unbound");
        return true;
    }

    void GpuOutputState::ReportDrawInGpuPass() {
        SayOnce(_saidDrawInGpuPass, "a 2D draw inside a pass of the GPU device is dropped (end the pass first)");
    }

    bool GpuOutputState::RequestCapture(CaptureCallback callback, StringView refusal) {
        const StringView reason = _lostReason.empty() ? refusal : _lostReason;
        // An empty callback asks for nothing, so there is nothing to refuse: it drops the pending request
        if (callback && !reason.empty()) {
            callback(std::unexpected(String(reason)));
            return false;
        }
        _capture.Replace(std::move(callback), {});
        return true;
    }

    bool GpuOutputState::RequestTargetCapture(IntrusivePtr<IRenderTarget> target, CaptureCallback callback) {
        StringView reason = _lostReason;
        if (!target) {
            reason = "the capture needs a live render target of this renderer";
        } else if (target->GetColorFormat() != ColorFormat::Output) {
            // The read-back is of four bytes a pixel
            reason = "the capture reads a target of CreateRenderTarget(), not one of another colour format";
        }
        if (!reason.empty()) {
            if (callback) {
                callback(std::unexpected(String(reason)));
            }
            return false;
        }
        _capture.Replace(std::move(callback), std::move(target));
        return true;
    }

    void GpuOutputState::LoseDevice(StringView reason) {
        // Before the callback, which may ask again
        _lostReason = reason;
        _capture.Answer(std::unexpected(String(reason)));
    }

    bool GpuOutputState::EndTargetCapture() {
        if (!_capture.target) {
            return false;
        }
        _capture.Answer(std::unexpected(String("ImGui was shut down before the capture was taken")));
        return true;
    }

    void GpuOutputState::ReleaseTargets() {
        _target = {};
        _capture.target = {};
    }

    void GpuOutputState::Reset() {
        ReleaseTargets();
        _frameColor = kOpaqueBlack;
        _clearColor = kOpaqueBlack;
        _boundColor = kOpaqueBlack;
        _lostReason = {};
        _saidDrawInGpuPass = false;
        _saidBindInGpuPass = false;
        _saidUnbindInGpuPass = false;
        _saidBoundAtPresent = false;
        // Last: the callback may call the renderer
        _capture.Answer(std::unexpected(String("the renderer was destroyed before the capture was taken")));
    }

    void GpuOutputState::SayOnce(bool& said, StringView what) const {
        if (!said) {
            said = true;
            LOG_ERROR("{}: {}", _backend, what);
        }
    }

}  // namespace BECore
