#include "JointComponent.h"

#include <BECore/Scene/ComponentProblems.h>
#include <BECore/Scene/Scene.h>
#include <Generated/JointComponent.gen.hpp>
#include <Physics/Components/RigidBodyComponent.h>
#include <Physics/Internal/PhysicsJointBuilder.h>
#include <Physics/Internal/PhysicsPose.h>
#include <Physics/Internal/PhysicsRules.h>
#include <Physics/PhysicsWorld2D.h>
#include <Physics/PhysicsWorld3D.h>

namespace BECore {

    void JointComponent::OnAttached() {
        if (Scene* const scene = GetNode().TryGetScene()) {
            _world = &scene->GetOrMakeSystem<PhysicsWorld2D>();
            _world->AddJoint(*this, {});
            _world3D = &scene->GetOrMakeSystem<PhysicsWorld3D>();
            _world3D->AddJoint(*this, {});
        }
    }

    void JointComponent::OnDetached() {
        if (_world != nullptr) {
            _world->RemoveJoint(*this, {});
            _world = nullptr;
        }
        if (_world3D != nullptr) {
            _world3D->RemoveJoint(*this, {});
            _world3D = nullptr;
        }
    }

    void JointComponent::OnPropertyWritten(StringView field) {
        if (_world != nullptr) {
            _world->ApplyChange(*this, field, {});
        }
        if (_world3D != nullptr) {
            _world3D->ApplyChange(*this, field, {});
        }
    }

    void JointComponent::ReportProblems(const SceneNode& node, ComponentProblems& problems) const {
        PhysicsJointTargets targets;
        if (Scene* const scene = node.TryGetScene()) {
            String segmentBuffer;
            targets = FindPhysicsJointTargets(scene->GetRootNode(), *this, segmentBuffer);
        } else {
            // A node file is in no scene and cannot say where the paths of an instance lead
            targets.refusalA = _bodyA.empty() ? PhysicsJointRefusal::NoNodeA : PhysicsJointRefusal::None;
            targets.refusalB = _bodyB.empty() ? PhysicsJointRefusal::NoNodeB : PhysicsJointRefusal::None;
        }
        for (const PhysicsJointRefusal refusal : {targets.refusalA, targets.refusalB}) {
            if (refusal != PhysicsJointRefusal::None) {
                ReportPhysicsJointRefusal(refusal, *this, problems);
            }
        }
        const RigidBodyComponent* const bodyA = targets.bodyA;
        const RigidBodyComponent* const bodyB = targets.bodyB;
        if (bodyA != nullptr && bodyB != nullptr && bodyA != bodyB && bodyA->GetBodyType() != RigidBodyType::Dynamic && bodyB->GetBodyType() != RigidBodyType::Dynamic) {
            problems.Add(ContentSeverity::Warning, {}, "neither body of the joint is dynamic, so the joint moves nothing");
        }

        const float unitsPerMeter = FindUnitsPerMeter(node);
        PhysicsJointBuilder builder(unitsPerMeter, problems);
        BuildJoint(builder);
        const bool noAxis =
            bodyA != nullptr ? !PlaceJointAxis(bodyA->GetNode(), ComposeAbove(bodyA->GetNode()).value_or(PhysicsFrame{}), builder.GetValues()).has_value() : builder.GetValues().badAxis;
        if (noAxis) {
            ReportPhysicsJointRefusal(PhysicsJointRefusal::BadAxis, *this, problems);
        }

        const auto checkAnchor = [this, unitsPerMeter, &problems](const RigidBodyComponent* body, const Vec3& anchor, PhysicsJointRefusal refusal) {
            // Without a body there is no scale to take the anchor by, so only its being a number is asked
            const bool placed = body != nullptr ? PlaceJointAnchor(body->GetNode(), ComposeAbove(body->GetNode()).value_or(PhysicsFrame{}), anchor, unitsPerMeter).has_value() : IsUsableOffset(anchor);
            if (!placed) {
                ReportPhysicsJointRefusal(refusal, *this, problems);
            }
        };
        checkAnchor(bodyA, _anchorA, PhysicsJointRefusal::BadAnchorA);
        checkAnchor(bodyB, _anchorB, PhysicsJointRefusal::BadAnchorB);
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
