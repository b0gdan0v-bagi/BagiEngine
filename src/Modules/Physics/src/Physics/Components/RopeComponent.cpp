#include "RopeComponent.h"

#include <BECore/Scene/ComponentProblems.h>
#include <BECore/Scene/Scene.h>
#include <Generated/RopeComponent.gen.hpp>
#include <Physics/Internal/PhysicsRules.h>
#include <Physics/Jolt/Rope/PhysicsRopes3D.h>
#include <Physics/PhysicsWorld3D.h>

namespace BECore {

    void RopeComponent::OnAttached() {
        if (Scene* const scene = GetNode().TryGetScene()) {
            _world3D = &scene->GetOrMakeSystem<PhysicsWorld3D>();
            _world3D->AddRope(*this, {});
        }
    }

    void RopeComponent::OnDetached() {
        if (_world3D != nullptr) {
            _world3D->RemoveRope(*this, {});
            _world3D = nullptr;
        }
    }

    bool RopeComponent::IsSpatial() const {
        return FindWorldKind(TryGetScene()) == PhysicsWorldKind::ThreeD;
    }

    void RopeComponent::OnPropertyWritten(StringView /*field*/) {
        if (_world3D != nullptr) {
            _world3D->ApplyChange(*this, {});
        }
    }

    void RopeComponent::ReportProblems(const SceneNode& node, ComponentProblems& problems) const {
        // A node file is in no scene and cannot say what the scene of an instance holds
        Scene* const scene = node.TryGetScene();
        const PhysicsWorldKind kind = FindWorldKind(scene);
        if (kind == PhysicsWorldKind::TwoD) {
            problems.Add(ContentSeverity::Error, {}, DescribeRopeRefusal3D(PhysicsRopeRefusal::TwoDimensional));
            return;
        }
        const float unitsPerMeter = kind == PhysicsWorldKind::ThreeD ? FindUnitsPerMeter(node) : PhysicsLimits::kDefaultUnitsPerMeter3D;
        const PhysicsRopeValues3D values = CheckRopeValues3D(*this, unitsPerMeter, problems);
        CheckRopePins3D(*this, scene, values, unitsPerMeter, problems);
        if (scene != nullptr && kind == PhysicsWorldKind::None) {
            problems.Add(ContentSeverity::Warning, {}, "the scene has no PhysicsWorld3DComponent, so nothing is simulated");
        }
    }

    void RopeComponent::OnEnabledChanged() {
        if (_world3D != nullptr) {
            _world3D->ApplyEnabled(*this, {});
        }
    }

    void RopeComponent::SetStart(const RopePin& pin) {
        _start = pin;
        OnPropertyWritten("start");
    }

    void RopeComponent::SetEnd(const RopePin& pin) {
        _end = pin;
        OnPropertyWritten("end");
    }

    void RopeComponent::SetPin(RopeEnd end, const RopePin& pin, float blendSeconds) {
        (end == RopeEnd::Start ? _start : _end) = pin;
        if (_world3D != nullptr) {
            // Written so that a number that is not one is no blend
            _world3D->SwitchPin(*this, end, blendSeconds > 0.0f ? eastl::min(blendSeconds, PhysicsLimits::kMaxRopeSwitchSeconds) : 0.0f, {});
        }
    }

    void RopeComponent::SetSwitchSeconds(float seconds) {
        _switchSeconds = seconds;
        OnPropertyWritten("switchSeconds");
    }

    void RopeComponent::SetSegments(int32_t segments) {
        _segments = segments;
        OnPropertyWritten("segments");
    }

    void RopeComponent::SetLength(float length) {
        _length = length;
        OnPropertyWritten("length");
    }

    void RopeComponent::SetRadius(float radius) {
        _radius = radius;
        OnPropertyWritten("radius");
    }

    void RopeComponent::SetStiffness(float stiffness) {
        _stiffness = stiffness;
        OnPropertyWritten("stiffness");
    }

    void RopeComponent::SetDamping(float damping) {
        _damping = damping;
        OnPropertyWritten("damping");
    }

    void RopeComponent::SetFriction(float friction) {
        _friction = friction;
        OnPropertyWritten("friction");
    }

    void RopeComponent::SetCollidesWith(const Vector<PoolString>& layers) {
        _collidesWith = layers;
        OnPropertyWritten("collidesWith");
    }

    void RopeComponent::SetJoints(const Vector<PoolString>& joints) {
        _joints = joints;
        OnPropertyWritten("joints");
    }

    Span<const Vec3> RopeComponent::GetParticles() const {
        return _world3D != nullptr ? _world3D->FindParticles(*this, {}) : Span<const Vec3>{};
    }

}  // namespace BECore
