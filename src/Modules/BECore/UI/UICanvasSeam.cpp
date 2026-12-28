#include "UICanvasSeam.h"

#include <BECore/GameManager/CoreManager.h>
#include <BECore/Input/UIInput.h>
#include <BECore/MainWindow/IMainWindow.h>
#include <BECore/Scene/NodeBox.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/UI/UIEnvironment.h>
#include <EASTL/algorithm.h>

namespace BECore {

    void WarnIgnoredExtendToOutput(const UICanvasScaleParams& params, bool& warned, StringView component, StringView kind) {
        const bool ignored = params.extendToOutput && params.space != CanvasSpace::SceneView;
        if (ignored && !warned) {
            LOG_WARNING("{}: extendToOutput applies to a SceneView {} only; ignored on a {} {}", component, kind, EnumUtils<CanvasSpace>::ToString(params.space), kind);
        }
        warned = ignored;
    }

    UILayoutContext MakeCanvasContext(const Scene* scene, const SceneNode* node, CanvasSpace space, float outputWidth, float outputHeight) {
        UILayoutContext context = CoreManager::GetUIEnvironment().MakeContext(CoreManager::GetMainWindow().Get(), outputWidth, outputHeight);
        if (scene) {
            context.sceneViewWidth = scene->GetViewWidth();
            context.sceneViewHeight = scene->GetViewHeight();
        }
        if (space == CanvasSpace::World) {
            // The other spaces stay where they are on the screen, and a moving camera must not lay them out again
            if (scene != nullptr) {
                context.cameraTransform = scene->GetCameraTransform();
            }
            if (node != nullptr) {
                if (const Optional<NodeBox> box = FindNodeBox(*node)) {
                    context.worldBox = box->GetUprightRect();
                }
            }
        }
        return context;
    }

    void UICanvasInput::Register(IUIInputHandler& handler, int order) {
        _handler = &handler;
        _order = order;
        CoreManager::GetUIInput().Register(handler, order);
    }

    void UICanvasInput::Reorder(int order) {
        if (!_handler || order == _order) {
            return;
        }
        UIInput& input = CoreManager::GetUIInput();
        input.Unregister(*_handler);
        _order = order;
        input.Register(*_handler, order);
    }

    void UICanvasInput::Unregister() {
        if (_handler) {
            CoreManager::GetUIInput().Unregister(*_handler);
            _handler = nullptr;
        }
    }

    void UICanvasInput::TakeButton(uint32_t which, uint8_t button) {
        const uint32_t bit = ButtonBit(button);
        if (bit == 0) {
            return;
        }
        const auto found = eastl::find_if(_pointers.begin(), _pointers.end(), [which](const Pointer& pointer) { return pointer.which == which; });
        if (found != _pointers.end()) {
            found->buttons |= bit;
        } else if (_pointers.size() < kMaxPointers) {
            _pointers.push_back({which, bit});
        }
    }

    bool UICanvasInput::ReleaseButton(uint32_t which, uint8_t button) {
        const auto found = eastl::find_if(_pointers.begin(), _pointers.end(), [which](const Pointer& pointer) { return pointer.which == which; });
        if (found == _pointers.end() || (found->buttons & ButtonBit(button)) == 0) {
            return false;
        }
        found->buttons &= ~ButtonBit(button);
        if (found->buttons == 0) {
            _pointers.erase(found);
        }
        return true;
    }

    bool UICanvasInput::ReleaseButton(uint8_t button) {
        const bool taken = HoldsButton(button);
        const uint32_t kept = ~ButtonBit(button);
        _unnamedButtons &= kept;
        for (Pointer& pointer : _pointers) {
            pointer.buttons &= kept;
        }
        _pointers.erase(eastl::remove_if(_pointers.begin(), _pointers.end(), [](const Pointer& pointer) { return pointer.buttons == 0; }), _pointers.end());
        return taken;
    }

    bool UICanvasInput::HoldsButton(uint8_t button) const {
        const uint32_t bit = ButtonBit(button);
        return (_unnamedButtons & bit) != 0 || eastl::any_of(_pointers.begin(), _pointers.end(), [bit](const Pointer& pointer) { return (pointer.buttons & bit) != 0; });
    }

    bool UICanvasInput::HoldsAnyButton(uint32_t which) const {
        return eastl::any_of(_pointers.begin(), _pointers.end(), [which](const Pointer& pointer) { return pointer.which == which; });
    }

}  // namespace BECore
