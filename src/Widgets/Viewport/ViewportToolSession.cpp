#include "ViewportToolSession.h"

#include <EASTL/algorithm.h>

namespace BECore {

    bool ViewportToolSession::Step(IAppDocumentTool* tool, const ViewportToolInput& input) {
        if (tool != _tool) {
            End();
            _tool = tool;
        }
        if (_tool == nullptr) {
            return false;
        }

        if (input.fingerCount >= 2) {
            End();
            _blocked = true;
        }
        if (_blocked) {
            const bool anyDown = input.fingerCount > 0 || eastl::any_of(eastl::begin(input.down), eastl::end(input.down), [](bool down) { return down; });
            if (anyDown) {
                return false;
            }
            _blocked = false;
        }

        const bool valid = input.positionValid && input.target.IsFinite() && input.scene.IsFinite();
        bool moved = valid && input.target != _event.target;
        if (valid) {
            _event.target = input.target;
            _event.scene = input.scene;
        }
        _event.targetSize = input.targetSize;
        _event.ctrl = input.ctrl;
        _event.shift = input.shift;

        if (_held) {
            if (!input.down[static_cast<size_t>(*_held)]) {
                Release(input.touch);
                moved = false;
            } else if (moved) {
                Send(AppDocumentPointerPhase::Drag);
            }
        }

        bool pressed = false;
        if (!_held && valid && input.allowPress && (input.hovered || input.active)) {
            for (size_t i = 0; i < kViewportToolButtonCount && !pressed; ++i) {
                // A finger has one button: the right click of a long press is for a context menu, not for a tool
                if (!input.clicked[i] || (input.touch && i != static_cast<size_t>(AppDocumentPointerButton::Left))) {
                    continue;
                }
                pressed = true;
                _held = static_cast<AppDocumentPointerButton>(i);
                _event.button = *_held;
                _event.clicks = input.clicks[i];
                _hovering = true;
                Send(AppDocumentPointerPhase::Press);
                if (!input.down[i]) {
                    Release(input.touch);
                }
                moved = false;
            }
        }

        if (!_held) {
            if (input.touch || !input.hovered || !input.allowPress) {
                Leave();
            } else if (valid && (!_hovering || moved)) {
                _hovering = true;
                Send(AppDocumentPointerPhase::Hover);
            }
        }
        return pressed;
    }

    void ViewportToolSession::Cancel() {
        End();
        _tool = nullptr;
        _blocked = false;
    }

    void ViewportToolSession::End() {
        if (_held) {
            _held.reset();
            Send(AppDocumentPointerPhase::Cancel);
        }
        Leave();
    }

    void ViewportToolSession::Release(bool touch) {
        _held.reset();
        Send(AppDocumentPointerPhase::Release);
        // A lifted finger is nowhere, a mouse is still where it let go
        if (touch) {
            Leave();
        }
    }

    void ViewportToolSession::Leave() {
        if (!_hovering) {
            return;
        }
        _hovering = false;
        Send(AppDocumentPointerPhase::Leave);
    }

    void ViewportToolSession::Send(AppDocumentPointerPhase phase) {
        _event.phase = phase;
        if (phase == AppDocumentPointerPhase::Hover || phase == AppDocumentPointerPhase::Leave) {
            _event.button = AppDocumentPointerButton::Left;
            _event.clicks = 0;
        }
        if (_tool != nullptr) {
            _tool->OnPointer(_event);
        }
    }

}  // namespace BECore
