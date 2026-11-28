#include "UICanvasSeam.h"

#include <BECore/GameManager/CoreManager.h>
#include <BECore/Input/UIInput.h>
#include <BECore/MainWindow/IMainWindow.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/UI/UIEnvironment.h>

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
        if (node != nullptr && space == CanvasSpace::World) {
            if (auto transform = node->GetComponent<TransformComponent>()) {
                context.worldBox = {transform->_x, transform->_y, transform->_width, transform->_height};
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

}  // namespace BECore
