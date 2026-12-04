#include "RectComponent.h"

#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/Scene/SceneNode.h>
#include <Generated/RectComponent.gen.hpp>

namespace BECore {

    void RectComponent::InvalidateNodeWorld() {
        const SceneNode* const node = TryGetNode();
        if (TransformComponent* const transform = node != nullptr ? node->FindTransform() : nullptr) {
            transform->InvalidateWorld();
        }
    }

}  // namespace BECore
