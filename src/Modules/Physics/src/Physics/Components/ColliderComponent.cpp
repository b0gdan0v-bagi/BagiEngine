#include "ColliderComponent.h"

#include <BECore/Scene/Scene.h>
#include <Generated/ColliderComponent.gen.hpp>
#include <Physics/PhysicsWorld2D.h>

namespace BECore {

    void ColliderComponent::OnAttached() {
        if (Scene* const scene = GetNode().TryGetScene()) {
            _world = &scene->GetOrMakeSystem<PhysicsWorld2D>();
            _world->AddCollider(*this, {});
        }
    }

    void ColliderComponent::OnDetached() {
        if (_world != nullptr) {
            _world->RemoveCollider(*this, {});
            _world = nullptr;
        }
    }

}  // namespace BECore
