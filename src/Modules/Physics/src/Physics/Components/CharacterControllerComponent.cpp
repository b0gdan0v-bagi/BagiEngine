#include "CharacterControllerComponent.h"

#include <BECore/Reflection/IDeserializer.h>
#include <BECore/Reflection/ISerializer.h>
#include <BECore/Scene/ComponentProblems.h>
#include <BECore/Scene/Scene.h>
#include <Generated/CharacterControllerComponent.gen.hpp>
#include <Physics/Internal/PhysicsRules.h>
#include <Physics/Jolt/Character/PhysicsCharacters3D.h>
#include <Physics/PhysicsWorld3D.h>
#include <Physics/RunVelocity.h>

namespace BECore {

    namespace {

        constexpr StringView kVelocityElement = "velocity";
        constexpr StringView kJumpSpeedAttribute = "jumpSpeed";

    }  // namespace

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
        if (!IsEnabled()) {
            DropHeldMotion();
        }
        if (_world3D != nullptr) {
            _world3D->ApplyEnabled(*this, {});
        }
    }

    void CharacterControllerComponent::SaveRunState(ISerializer& serializer, RunStateNotes& /*notes*/) {
        if (!IsEnabled()) {
            return;
        }
        Optional<CharacterMotion> motion = _world3D != nullptr ? _world3D->FindMotion(*this, {}) : Optional<CharacterMotion>();
        if (!motion) {
            motion = _heldMotion;
        }
        if (motion) {
            WriteRunVelocity(serializer, kVelocityElement, motion->velocity);
            if (motion->jumpSpeed > 0.0f) {
                serializer.WriteAttribute(kJumpSpeedAttribute, motion->jumpSpeed);
            }
        }
    }

    bool CharacterControllerComponent::ReadRunState(IDeserializer& deserializer) {
        Optional<Vec3> velocity;
        float jumpSpeed = 0.0f;
        static_cast<void>(deserializer.ReadAttribute(kJumpSpeedAttribute, jumpSpeed));
        if (!ReadRunVelocity(deserializer, kVelocityElement, velocity)) {
            return false;
        }
        if (velocity) {
            _heldMotion = CharacterMotion{*velocity, jumpSpeed};
        }
        return true;
    }

    void CharacterControllerComponent::ApplyRunState(const IComponent& dumped) {
        if (!IsEnabled()) {
            return;
        }
        StopWalk();  // a dump holds no walk
        _heldMotion = static_cast<const CharacterControllerComponent&>(dumped)._heldMotion;
        if (_world3D != nullptr) {
            _world3D->ApplyHeldMotion(*this, {});
        }
    }

    void CharacterControllerComponent::SetMoveVelocity(const Vec3& velocity) {
        _moveVelocity = velocity;
        OnPropertyWritten("moveVelocity");
    }

    void CharacterControllerComponent::Jump(float speed) {
        // A character that a load has yet to make is as good as there
        if (_heldMotion && speed > 0.0f) {
            _heldMotion->jumpSpeed = speed;
        }
        if (_world3D != nullptr) {
            _world3D->Jump(*this, speed, {});
        }
    }

    bool CharacterControllerComponent::WalkTo(const Vec3& point, const Optional<CharacterWalkOptions>& options) {
        return StartWalk(point, options ? *options : CharacterWalkOptions{}).has_value();
    }

    std::expected<CharacterWalkProgress, CharacterWalkRefusal> CharacterControllerComponent::StartWalk(const Vec3& point, const CharacterWalkOptions& options) {
        if (_world3D == nullptr) {
            return std::unexpected(CharacterWalkRefusal{});
        }
        return _world3D->StartWalk(*this, point, options, {});
    }

    Optional<CharacterWalkProgress> CharacterControllerComponent::FindWalk() const {
        return _world3D != nullptr ? _world3D->FindWalk(*this, {}) : Optional<CharacterWalkProgress>{};
    }

    void CharacterControllerComponent::StopWalk() {
        if (_world3D != nullptr) {
            _world3D->StopWalk(*this, {});
        }
    }

    CharacterWalkState CharacterControllerComponent::GetWalkState() const {
        const Optional<CharacterWalkProgress> walk = FindWalk();
        return walk ? walk->state : CharacterWalkState::Idle;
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
