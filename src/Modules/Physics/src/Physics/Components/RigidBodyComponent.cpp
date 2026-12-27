#include "RigidBodyComponent.h"

#include <BECore/Control/JsonWriter.h>
#include <BECore/Scene/ComponentProblems.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/Scene/RunStateNotes.h>
#include <BECore/Scene/Scene.h>
#include <Generated/RigidBodyComponent.gen.hpp>
#include <Physics/Internal/PhysicsPose.h>
#include <Physics/Internal/PhysicsRules.h>
#include <Physics/Internal/PhysicsWorld2DState.h>
#include <Physics/Jolt/PhysicsPose3D.h>
#include <Physics/PhysicsSimulation.h>
#include <Physics/PhysicsWorld2D.h>
#include <Physics/PhysicsWorld3D.h>
#include <Physics/RunVelocity.h>

namespace BECore {

    namespace {

        constexpr StringView kLinearVelocity = "linearVelocity";
        constexpr StringView kAngularVelocity = "angularVelocity";

    }  // namespace

    bool RigidBodyComponent::IsSpatial() const {
        return FindWorldKind(TryGetScene()) == PhysicsWorldKind::ThreeD;
    }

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
        const auto dropWritten = [field](Optional<HeldVelocity>& held, StringView name, const Vec3& value) {
            if (held && (field.empty() ? !(held->field == value) : field == name)) {
                held.reset();
            }
        };
        dropWritten(_heldLinear, kLinearVelocity, _linearVelocity);
        dropWritten(_heldAngular, kAngularVelocity, _angularVelocity);
        if (_bodyType == RigidBodyType::Static) {
            DropHeldVelocities();
        }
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
        // A body switched on starts with its fields
        if (!IsEnabled()) {
            DropHeldVelocities();
        }
        if (_world != nullptr) {
            _world->ApplyEnabled(*this, {});
        }
        if (_world3D != nullptr) {
            _world3D->ApplyEnabled(*this, {});
        }
    }

    void RigidBodyComponent::SaveRunState(ISerializer& serializer, RunStateNotes& notes) {
        // Neither a disabled nor a static body keeps a velocity
        if (!IsEnabled() || _bodyType == RigidBodyType::Static) {
            return;
        }
        if (const Optional<Vec3> linear = FindReachedLinearVelocity()) {
            WriteRunVelocity(serializer, kLinearVelocity, *linear);
        }
        if (const Optional<Vec3> angular = FindReachedAngularVelocity()) {
            WriteRunVelocity(serializer, kAngularVelocity, *angular);
        }
        if (_pushes) {
            notes.CannotSave("the waiting pushes", "a force, an impulse or a torque given since the last step is lost in a load");
        }
    }

    bool RigidBodyComponent::ReadRunState(IDeserializer& deserializer) {
        Optional<Vec3> linear;
        Optional<Vec3> angular;
        if (!ReadRunVelocity(deserializer, kLinearVelocity, linear) || !ReadRunVelocity(deserializer, kAngularVelocity, angular)) {
            return false;
        }
        if (linear) {
            _heldLinear = HeldVelocity{*linear, _linearVelocity};
        }
        if (angular) {
            _heldAngular = HeldVelocity{*angular, _angularVelocity};
        }
        return true;
    }

    void RigidBodyComponent::ApplyRunState(const IComponent& dumped) {
        if (!IsEnabled() || _bodyType == RigidBodyType::Static) {
            return;
        }
        const RigidBodyComponent& kept = static_cast<const RigidBodyComponent&>(dumped);
        _heldLinear = kept._heldLinear;
        _heldAngular = kept._heldAngular;
        // A body that came through the load takes them now; else they wait for the step that makes one
        if (_world != nullptr) {
            _world->ApplyHeldVelocities(*this, {});
        }
        if (_world3D != nullptr) {
            _world3D->ApplyHeldVelocities(*this, {});
        }
    }

    RigidBodySettings RigidBodyComponent::GetStartSettings() const {
        RigidBodySettings settings = GetSettings();
        settings.linearVelocity = GetHeldLinearVelocity().value_or(settings.linearVelocity);
        settings.angularVelocity = GetHeldAngularVelocity().value_or(settings.angularVelocity);
        return settings;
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

    Optional<Vec3> RigidBodyComponent::FindReachedLinearVelocity() const {
        const Optional<Vec3> live = FindLiveLinearVelocity();
        return live ? live : GetHeldLinearVelocity();
    }

    Vec3 RigidBodyComponent::GetLinearVelocity() const {
        return FindReachedLinearVelocity().value_or(_linearVelocity);
    }

    void RigidBodyComponent::SetLinearVelocity(const Vec3& velocity) {
        _linearVelocity = velocity;
        _heldLinear.reset();
        if (_world != nullptr) {
            _world->ApplyLinearVelocity(*this, {});
        }
        if (_world3D != nullptr) {
            _world3D->ApplyLinearVelocity(*this, {});
        }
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

    Optional<Vec3> RigidBodyComponent::FindReachedAngularVelocity() const {
        const Optional<Vec3> live = FindLiveAngularVelocity();
        return live ? live : GetHeldAngularVelocity();
    }

    Vec3 RigidBodyComponent::GetAngularVelocity() const {
        return FindReachedAngularVelocity().value_or(_angularVelocity);
    }

    void RigidBodyComponent::SetAngularVelocity(const Vec3& velocity) {
        _angularVelocity = velocity;
        _heldAngular.reset();
        if (_world != nullptr) {
            _world->ApplyAngularVelocity(*this, {});
        }
        if (_world3D != nullptr) {
            _world3D->ApplyAngularVelocity(*this, {});
        }
    }

    bool RigidBodyComponent::TakesForces() const {
        // Held until a world steps again, the forces of every pass in between would act at once and launch the body
        if (_world == nullptr || PhysicsSimulation::GetInstance().IsPaused()) {
            return false;
        }
        return FindWorldKind(TryGetScene()) == PhysicsWorldKind::TwoD ? _world->WillStep() : _world3D->WillStep();
    }

    void RigidBodyComponent::AddForce(const Vec3& force) {
        if (TakesForces()) {
            Push(&RigidBodyPushes::force, force, "a force");
        }
    }

    void RigidBodyComponent::AddImpulse(const Vec3& impulse) {
        Push(&RigidBodyPushes::impulse, impulse, "an impulse");
    }

    void RigidBodyComponent::AddTorque(const Vec3& torque) {
        if (TakesForces()) {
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
