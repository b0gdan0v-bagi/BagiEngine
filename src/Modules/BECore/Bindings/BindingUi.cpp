#include "BindingUi.h"

#include <BECore/GameManager/CoreManager.h>
#include <BECore/Scene/IComponent.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/UI/UICanvasComponent.h>
#include <BECore/UI/UIVars.h>
#include <BECore/UI/UIWindows.h>
#include <Events/InputEvents.h>
#include <Generated/BindingUi.gen.hpp>

namespace BECore {

    namespace {

        /// Shows or hides the element in every canvas of @p node and below it; true when a canvas has it
        bool ShowElements(const SceneNode& node, PoolString element, bool visible) {
            bool found = false;
            if (const auto canvas = node.GetComponent<UICanvasComponent>()) {
                if (const UIElement* shown = canvas->GetRoot().FindByName(element)) {
                    found = true;
                    // Every write lays the canvas out again, also one of what it says already
                    if (shown->style.visible != visible) {
                        canvas->SetElementVisible(element, visible);
                    }
                }
            }
            for (const auto& child : node.GetChildren()) {
                found |= ShowElements(*child, element, visible);
            }
            return found;
        }

    }  // namespace

    void BindingUi::Reset(StringView documentName) {
        _documentName.assign(documentName.data(), documentName.size());
        _missingCanvases.clear();
        _missingElements.clear();
    }

    void BindingUi::SetCanvasVisible(PoolString node, bool visible) {
        Scene* scene = _owner != nullptr ? _owner->TryGetScene() : nullptr;
        if (scene == nullptr || UICanvasComponent::SetVisibleByName(*scene, node, visible) || !_missingCanvases.insert(node).second) {
            return;
        }
        LOG_WARNING("Bindings '{}': SetCanvasVisible: the scene has no canvas on a node '{}'", _documentName, node.ToStringView());
    }

    void BindingUi::SetElementVisible(PoolString element, bool visible) {
        Scene* scene = _owner != nullptr ? _owner->TryGetScene() : nullptr;
        if (scene == nullptr || ShowElements(scene->GetRootNode(), element, visible) || !_missingElements.insert(element).second) {
            return;
        }
        LOG_WARNING("Bindings '{}': SetElementVisible: no canvas of the scene has an element '{}'", _documentName, element.ToStringView());
    }

    void BindingUi::SetVar(PoolString name, PoolString value) {
        CoreManager::GetUIVars().Set(name, value.ToStringView());
    }

    void BindingUi::SetVarBool(PoolString name, bool value) {
        CoreManager::GetUIVars().Set(name, value);
    }

    void BindingUi::SetVarInt(PoolString name, int32_t value) {
        CoreManager::GetUIVars().Set(name, value);
    }

    void BindingUi::OpenWindow(PoolString window) {
        CoreManager::GetUIWindows().Open(window);
    }

    void BindingUi::CloseWindow(PoolString window) {
        CoreManager::GetUIWindows().Close(window);
    }

    void BindingUi::QueueWindow(PoolString window, PoolString value) {
        CoreManager::GetUIWindows().Enqueue(window, value);
    }

    void BindingUi::ClearWindows() {
        CoreManager::GetUIWindows().Clear();
    }

    void BindingUi::Act(PoolString action, PoolString value) {
        InputEvents::ActionEvent::Emit(action, value);
    }

}  // namespace BECore
