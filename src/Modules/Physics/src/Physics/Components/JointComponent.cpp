#include "JointComponent.h"

#include <BECore/Scene/Scene.h>
#include <Generated/JointComponent.gen.hpp>
#include <Physics/PhysicsWorld2D.h>

namespace BECore {

    void JointComponent::OnAttached() {
        if (Scene* const scene = GetNode().TryGetScene()) {
            _world = &scene->GetOrMakeSystem<PhysicsWorld2D>();
            _world->AddJoint(*this, {});
        }
    }

    void JointComponent::OnDetached() {
        if (_world != nullptr) {
            _world->RemoveJoint(*this, {});
            _world = nullptr;
        }
    }

    void JointComponent::OnPropertyWritten(StringView field) {
        if (_world != nullptr) {
            _world->ApplyChange(*this, field, {});
        }
    }

    void JointComponent::SetBodies(StringView bodyA, StringView bodyB) {
        _bodyA = bodyA;
        _bodyB = bodyB;
        OnPropertyWritten({});
    }

    void JointComponent::SetAnchors(const Vec3& anchorA, const Vec3& anchorB) {
        _anchorA = anchorA;
        _anchorB = anchorB;
        OnPropertyWritten("anchorA");
    }

}  // namespace BECore
