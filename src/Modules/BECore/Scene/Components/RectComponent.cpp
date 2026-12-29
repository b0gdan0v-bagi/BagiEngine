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

    Vec2 PivotInBox(const RectComponent* rect) {
        if (rect == nullptr) {
            return {};
        }
        const Vec2 size = rect->GetSize();
        const Vec2 pivot = rect->GetPivot();
        return {pivot.x * size.x, pivot.y * size.y};
    }

}  // namespace BECore
