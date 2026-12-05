#pragma once

#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Scene/IComponent.h>

namespace BECore {

    /**
     * @brief Draws the node and its whole subtree as one block of the draw order (Scene::Draw()): nothing from outside comes between its nodes.
     *
     * A marker with no fields. The layers of the nodes below it count within the block, and SceneNode::SetDrawKey() orders its direct children.
     */
    class SortingGroupComponent : public IComponent {
        BE_CLASS(SortingGroupComponent, ICON = layers, CATEGORY = render)
    public:
        SortingGroupComponent() = default;
        ~SortingGroupComponent() override = default;

        bool IsDrawGroup() const override {
            return true;
        }
        bool HasOnDraw() const override {
            return false;
        }
        /// The order is built from the component being there, so there is nothing to switch off
        bool CanBeDisabled() const override {
            return false;
        }
    };

}  // namespace BECore
