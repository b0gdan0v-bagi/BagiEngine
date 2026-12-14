#include "RigidBodyComponent.h"

#include <BECore/Scene/ComponentProblems.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/Scene/Scene.h>
#include <Generated/RigidBodyComponent.gen.hpp>
#include <Physics/Internal/PhysicsPose.h>
#include <Physics/Internal/PhysicsRules.h>
#include <Physics/Internal/PhysicsWorld2DState.h>
#include <Physics/Jolt/PhysicsPose3D.h>
#include <Physics/PhysicsWorld2D.h>
#include <Physics/PhysicsWorld3D.h>

namespace BECore {

    void RigidBodyComponent::OnAttached() {
        if (Scene* const scene = GetNode().TryGetScene()) {
            _world = &scene->GetOrMakeSystem<PhysicsWorld2D>();
            _world->AddBody(*this, {});
            _world3D = &scene->GetOrMakeSystem<PhysicsWorld3D>();
            _world3D->AddBody(*this, {});
        }
    }

    void RigidBodyComponent::OnDetached() {
        if (_world != nullptr) {
            _world->RemoveBody(*this, {});
            _world = nullptr;
        }
        if (_world3D != nullptr) {
            _world3D->RemoveBody(*this, {});
            _world3D = nullptr;
        }
    }

    void RigidBodyComponent::OnPropertyWritten(StringView field) {
        if (_world != nullptr) {
            _world->ApplyField(*this, field, {});
        }
        if (_world3D != nullptr) {
            _world3D->ApplyField(*this, field, {});
        }
    }

    void RigidBodyComponent::ReportProblems(const SceneNode& node, ComponentProblems& problems) const {
        const auto refuse = [&node, &problems](PhysicsBodyRefusal refusal, StringView field) { problems.Add(ContentSeverity::Error, field, DescribeBodyRefusal(refusal, node)); };
        // A node file is in no scene and cannot say what the scene of an instance holds
        const Scene* const scene = node.TryGetScene();
        const PhysicsWorldKind kind = FindWorldKind(scene);
        const float unitsPerMeter = FindUnitsPerMeter(node);
        const TransformComponent* const transform = node.FindTransform();
        if (transform == nullptr) {
            refuse(PhysicsBodyRefusal::NoTransform, {});
        }
        if (kind == PhysicsWorldKind::ThreeD) {
            if (const Optional<PhysicsFrame3D> above = ComposeAbove3D(node); !above) {
                refuse(PhysicsBodyRefusal::UnevenScaleAbove, {});
            } else if (transform != nullptr && !ToBodyPose3D(ReadBodyInputs3D(*transform, *above), unitsPerMeter)) {
                refuse(PhysicsBodyRefusal::OutOfReach, {});
            }
        } else if (const Optional<PhysicsFrame> above = ComposeAbove(node); !above) {
            refuse(PhysicsBodyRefusal::UnevenScaleAbove, {});
        } else if (transform != nullptr && !ToBodyPose(ReadBodyInputs(node, *transform, *above), unitsPerMeter)) {
            refuse(PhysicsBodyRefusal::OutOfReach, {});
        }
        if (_bodyType == RigidBodyType::Dynamic && FindMovingBodyNodeAbove(node) != nullptr) {
            refuse(PhysicsBodyRefusal::MovingBodyAbove, "bodyType");
        }
        if (kind == PhysicsWorldKind::ThreeD) {
            static_cast<void>(CheckBodyValues3D(GetSettings(), unitsPerMeter, problems));
        } else {
            static_cast<void>(CheckBodyValues(GetSettings(), unitsPerMeter, problems));
        }
        if (scene != nullptr && kind == PhysicsWorldKind::None) {
            problems.Add(ContentSeverity::Warning, {}, "the scene has no PhysicsWorld2DComponent or PhysicsWorld3DComponent, so nothing is simulated");
        }
    }

    void RigidBodyComponent::OnEnabledChanged() {
        if (_world != nullptr) {
            _world->ApplyEnabled(*this, {});
        }
        if (_world3D != nullptr) {
            _world3D->ApplyEnabled(*this, {});
        }
    }

    Vec3 RigidBodyComponent::GetLinearVelocity() const {
        if (_world3D != nullptr && _world3D->IsBuilt()) {
            if (const Optional<Vec3> live = _world3D->FindLinearVelocity(*this, {})) {
                return *live;
            }
        } else if (_world != nullptr) {
            if (const Optional<Vec3> live = _world->FindLinearVelocity(*this, {})) {
                return *live;
            }
        }
        return _linearVelocity;
    }

    void RigidBodyComponent::SetLinearVelocity(const Vec3& velocity) {
        _linearVelocity = velocity;
        if (_world != nullptr) {
            _world->ApplyLinearVelocity(*this, {});
        }
        if (_world3D != nullptr) {
            _world3D->ApplyLinearVelocity(*this, {});
        }
    }

    Vec3 RigidBodyComponent::GetAngularVelocity() const {
        if (_world3D != nullptr && _world3D->IsBuilt()) {
            if (const Optional<Vec3> live = _world3D->FindAngularVelocity(*this, {})) {
                return *live;
            }
        } else if (_world != nullptr) {
            if (const Optional<Vec3> live = _world->FindAngularVelocity(*this, {})) {
                return *live;
            }
        }
        return _angularVelocity;
    }

    void RigidBodyComponent::SetAngularVelocity(const Vec3& velocity) {
        _angularVelocity = velocity;
        if (_world != nullptr) {
            _world->ApplyAngularVelocity(*this, {});
        }
        if (_world3D != nullptr) {
            _world3D->ApplyAngularVelocity(*this, {});
        }
    }

    void RigidBodyComponent::SetSleepAllowed(bool allowed) {
        _sleepAllowed = allowed;
        OnPropertyWritten("sleepAllowed");
    }

    bool RigidBodyComponent::IsAwake() const {
        if (_world3D != nullptr && _world3D->IsBuilt()) {
            return _world3D->IsAwake(*this, {});
        }
        return _world != nullptr && _world->IsAwake(*this, {});
    }

}  // namespace BECore
