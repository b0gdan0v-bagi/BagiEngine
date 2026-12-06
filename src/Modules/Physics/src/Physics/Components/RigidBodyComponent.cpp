#include "RigidBodyComponent.h"

#include <BECore/Scene/Scene.h>
#include <Generated/RigidBodyComponent.gen.hpp>
#include <Physics/PhysicsWorld2D.h>

namespace BECore {

    void RigidBodyComponent::OnAttached() {
        if (Scene* const scene = GetNode().TryGetScene()) {
            _world = &scene->GetOrMakeSystem<PhysicsWorld2D>();
            _world->AddBody(*this, {});
        }
    }

    void RigidBodyComponent::OnDetached() {
        if (_world != nullptr) {
            _world->RemoveBody(*this, {});
            _world = nullptr;
        }
    }

    void RigidBodyComponent::OnEnabledChanged() {
        if (_world != nullptr) {
            _world->ApplyEnabled(*this, {});
        }
    }

    Vec3 RigidBodyComponent::GetLinearVelocity() const {
        if (_world != nullptr) {
            if (const Optional<Vec3> live = _world->FindLinearVelocity(*this, {})) {
                return *live;
            }
        }
        return _linearVelocity;
    }

    void RigidBodyComponent::SetLinearVelocity(const Vec3& velocity) {
        _linearVelocity = velocity;
        if (_world != nullptr) {
            _world->ApplyLinearVelocity(*this, velocity, {});
        }
    }

    Vec3 RigidBodyComponent::GetAngularVelocity() const {
        if (_world != nullptr) {
            if (const Optional<Vec3> live = _world->FindAngularVelocity(*this, {})) {
                return *live;
            }
        }
        return _angularVelocity;
    }

    void RigidBodyComponent::SetAngularVelocity(const Vec3& velocity) {
        _angularVelocity = velocity;
        if (_world != nullptr) {
            _world->ApplyAngularVelocity(*this, velocity, {});
        }
    }

    bool RigidBodyComponent::IsAwake() const {
        return _world != nullptr && _world->IsAwake(*this, {});
    }

}  // namespace BECore
