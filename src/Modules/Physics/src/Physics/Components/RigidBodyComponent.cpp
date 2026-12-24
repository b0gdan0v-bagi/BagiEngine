#include "RigidBodyComponent.h"

#include <BECore/Control/JsonWriter.h>
#include <BECore/Scene/ComponentProblems.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/Scene/Scene.h>
#include <Generated/RigidBodyComponent.gen.hpp>
#include <Physics/Internal/PhysicsPose.h>
#include <Physics/Internal/PhysicsRules.h>
#include <Physics/Internal/PhysicsWorld2DState.h>
#include <Physics/Jolt/PhysicsPose3D.h>
#include <Physics/PhysicsSimulation.h>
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
        _pushes.reset();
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
        _pushRefused = false;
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

    void RigidBodyComponent::WriteLiveMember(JsonWriter& writer) const {
        const Optional<Vec3> linear = FindLiveLinearVelocity();
        const Optional<Vec3> angular = FindLiveAngularVelocity();
        if (!linear || !angular) {
            return;
        }
        const auto writeVector = [&writer](StringView key, const Vec3& value) {
            writer.Key(key);
            writer.BeginObject();
            writer.Member("x", value.x);
            writer.Member("y", value.y);
            writer.Member("z", value.z);
            writer.EndObject();
        };
        writer.Key("live");
        writer.BeginObject();
        writeVector("angularVelocity", *angular);
        writer.Member("awake", IsAwake());
        writeVector("linearVelocity", *linear);
        writer.EndObject();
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
        return FindLiveLinearVelocity().value_or(_linearVelocity);
    }

    Optional<Vec3> RigidBodyComponent::FindLiveLinearVelocity() const {
        if (_world3D != nullptr && _world3D->IsBuilt()) {
            return _world3D->FindLinearVelocity(*this, {});
        }
        if (_world != nullptr) {
            return _world->FindLinearVelocity(*this, {});
        }
        return {};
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
        return FindLiveAngularVelocity().value_or(_angularVelocity);
    }

    Optional<Vec3> RigidBodyComponent::FindLiveAngularVelocity() const {
        if (_world3D != nullptr && _world3D->IsBuilt()) {
            return _world3D->FindAngularVelocity(*this, {});
        }
        if (_world != nullptr) {
            return _world->FindAngularVelocity(*this, {});
        }
        return {};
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

    void RigidBodyComponent::AddForce(const Vec3& force) {
        // Held over the paused passes it would launch the body on resume
        if (!PhysicsSimulation::GetInstance().IsPaused()) {
            Push(&RigidBodyPushes::force, force, "a force");
        }
    }

    void RigidBodyComponent::AddImpulse(const Vec3& impulse) {
        Push(&RigidBodyPushes::impulse, impulse, "an impulse");
    }

    void RigidBodyComponent::AddTorque(const Vec3& torque) {
        if (!PhysicsSimulation::GetInstance().IsPaused()) {
            Push(&RigidBodyPushes::torque, torque, "a torque");
        }
    }

    void RigidBodyComponent::Push(Vec3 RigidBodyPushes::* part, const Vec3& value, StringView what) {
        // Out of the live tree no world takes it
        if (_world == nullptr) {
            return;
        }
        if (!IsUsablePush(value)) {
            if (!_pushRefused) {
                _pushRefused = true;
                LOG_ERROR("Physics: {} on the node '{}' is not a number: it is ignored", what, PhysicsNodePath(GetNode()));
            }
            return;
        }
        // A push of nothing is none: it wakes no body
        if (value == Vec3{}) {
            return;
        }
        if (!_pushes) {
            _pushes.emplace();
        }
        Vec3& sum = (*_pushes).*part;
        constexpr float kMost = PhysicsLimits::kMaxPush;
        sum = {eastl::clamp(sum.x + value.x, -kMost, kMost), eastl::clamp(sum.y + value.y, -kMost, kMost), eastl::clamp(sum.z + value.z, -kMost, kMost)};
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
