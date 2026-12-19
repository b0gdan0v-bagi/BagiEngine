#include "CharacterControllerComponent.h"

#include <BECore/Scene/ComponentProblems.h>
#include <BECore/Scene/Scene.h>
#include <Generated/CharacterControllerComponent.gen.hpp>
#include <Physics/Internal/PhysicsRules.h>
#include <Physics/Jolt/Character/PhysicsCharacters3D.h>
#include <Physics/PhysicsWorld3D.h>

namespace BECore {

    void CharacterControllerComponent::OnAttached() {
        if (Scene* const scene = GetNode().TryGetScene()) {
            _world3D = &scene->GetOrMakeSystem<PhysicsWorld3D>();
            _world3D->AddCharacter(*this, {});
        }
    }

    void CharacterControllerComponent::OnDetached() {
        if (_world3D != nullptr) {
            _world3D->RemoveCharacter(*this, {});
            _world3D = nullptr;
        }
    }

    void CharacterControllerComponent::OnPropertyWritten(StringView /*field*/) {
        if (_world3D != nullptr) {
            _world3D->ApplyChange(*this, {});
        }
    }

    void CharacterControllerComponent::ReportProblems(const SceneNode& node, ComponentProblems& problems) const {
        // A node file is in no scene and cannot say what the scene of an instance holds
        const Scene* const scene = node.TryGetScene();
        const PhysicsWorldKind kind = FindWorldKind(scene);
        if (kind == PhysicsWorldKind::TwoD) {
            problems.Add(ContentSeverity::Error, {}, DescribeCharacterRefusal3D(PhysicsCharacterRefusal::TwoDimensional, node));
            return;
        }
        const float unitsPerMeter = kind == PhysicsWorldKind::ThreeD ? FindUnitsPerMeter(node) : PhysicsLimits::kDefaultUnitsPerMeter3D;
        const PhysicsCharacterCheck3D check = CheckCharacter3D(*this, node, unitsPerMeter);
        if (check.refusal != PhysicsCharacterRefusal::None && check.refusal != PhysicsCharacterRefusal::ColliderDisabled) {
            problems.Add(ContentSeverity::Error, {}, DescribeCharacterRefusal3D(check.refusal, node));
        }
        static_cast<void>(CheckCharacterValues3D(GetSettings(), unitsPerMeter, problems));
        if (scene != nullptr && kind == PhysicsWorldKind::None) {
            problems.Add(ContentSeverity::Warning, {}, "the scene has no PhysicsWorld3DComponent, so nothing is simulated");
        }
    }

    void CharacterControllerComponent::OnEnabledChanged() {
        if (_world3D != nullptr) {
            _world3D->ApplyEnabled(*this, {});
        }
    }

    void CharacterControllerComponent::SetMoveVelocity(const Vec3& velocity) {
        _moveVelocity = velocity;
        OnPropertyWritten("moveVelocity");
    }

    void CharacterControllerComponent::Jump(float speed) {
        if (_world3D != nullptr) {
            _world3D->Jump(*this, speed, {});
        }
    }

    Vec3 CharacterControllerComponent::GetVelocity() const {
        return _world3D != nullptr ? _world3D->FindVelocity(*this, {}) : Vec3{};
    }

    CharacterGroundState CharacterControllerComponent::GetGroundState() const {
        return _world3D != nullptr ? _world3D->FindGroundState(*this, {}) : CharacterGroundState::InAir;
    }

    Vec3 CharacterControllerComponent::GetGroundNormal() const {
        return _world3D != nullptr ? _world3D->FindGroundNormal(*this, {}) : Vec3{};
    }

    SceneNode* CharacterControllerComponent::GetGroundNode() const {
        return _world3D != nullptr ? _world3D->FindGroundNode(*this, {}) : nullptr;
    }

}  // namespace BECore
