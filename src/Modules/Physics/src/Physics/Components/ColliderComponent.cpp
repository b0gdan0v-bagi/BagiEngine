#include "ColliderComponent.h"

#include <BECore/Scene/ComponentProblems.h>
#include <BECore/Scene/Scene.h>
#include <Generated/ColliderComponent.gen.hpp>
#include <Physics/Components/RigidBodyComponent.h>
#include <Physics/Internal/ColliderShapeBuilder.h>
#include <Physics/Internal/PhysicsLayers.h>
#include <Physics/Internal/PhysicsPose.h>
#include <Physics/Internal/PhysicsRules.h>
#include <Physics/Internal/PhysicsWorld2DState.h>
#include <Physics/Jolt/ColliderShapeBuilder3D.h>
#include <Physics/Jolt/PhysicsWorld3DState.h>
#include <Physics/PhysicsWorld2D.h>
#include <Physics/PhysicsWorld3D.h>
#include <cmath>

namespace BECore {

    namespace {

        /// The fields no shape depends on: making it anew would end and begin its touches, and send their actions again
        constexpr Array<StringView, 5> kFieldsOutsideTheShape{"reportContacts", "enterAction", "exitAction", "hitAction", "hitActionMinSpeed"};

        /// A warning for each name of the mask of @p collider that is the layer of no collider of @p world, a PhysicsWorld2D or a PhysicsWorld3D
        template <typename TWorld>
        void ReportUnknownLayers(const ColliderComponent& collider, const TWorld& world, ComponentProblems& problems) {
            const auto& records = world.GetState().colliders.GetAll();
            for (const PoolString name : collider.GetCollisionMask()) {
                const PoolString layer = PhysicsLayers::Resolve(name);
                const bool known = eastl::any_of(records.begin(), records.end(),
                                                 [layer](const auto& record) { return record.component != nullptr && PhysicsLayers::Resolve(record.component->GetCollisionLayer()) == layer; });
                if (!known) {
                    problems.Add(ContentSeverity::Warning, "collisionMask", Format("'{}' of the mask is the layer of no collider of the scene", layer.CStr()));
                }
            }
        }

        /// What the 3D world makes of @p collider on @p node, in the body of @p origin: the findings of its placement and of the shape it asks for
        void ReportShape3D(const ColliderComponent& collider, const SceneNode& origin, const SceneNode& node, const PhysicsMaterial& material, ComponentProblems& problems) {
            const Optional<PhysicsFrame3D> above = ComposeAbove3D(origin);
            Optional<ColliderPlacement3D> placement = PlaceCollider3D(origin, above.value_or(PhysicsFrame3D{}), node, collider.GetOffset(), FindUnitsPerMeter(node));
            if (!placement) {
                ReportUnevenPlacement3D(problems);
            } else if (CheckOffset(collider.GetOffset(), problems)) {
                const RigidBodyComponent* const body = FindBodyComponent(origin);
                placement->onDynamicBody = body != nullptr && body->GetBodyType() == RigidBodyType::Dynamic;
                placement->onKinematicBody = body != nullptr && body->GetBodyType() == RigidBodyType::Kinematic;
                ColliderShapeBuilder3D builder(*placement, material.density, problems);
                const PoolString modelPath = collider.GetModelPath(node);
                ModelShapeCache3D cache;  // one for this collider: a validation asks once
                if (!modelPath.Empty()) {
                    builder.SetModel(LoadColliderModel3D(modelPath), modelPath, cache);
                }
                collider.BuildShape(builder);
                if (!builder.WasAsked()) {
                    ReportFlatShape3D(problems);
                }
            }
        }

    }  // namespace

    void ColliderComponent::BuildShape(ColliderShapeBuilder3D& /*builder*/) const {}

    PoolString ColliderComponent::GetModelPath(const SceneNode& /*node*/) const {
        return {};
    }

    const TerrainComponent* ColliderComponent::FindTerrain(const SceneNode& /*node*/) const {
        return nullptr;
    }

    IntrusivePtr<TerrainShapeBuild3D> ColliderComponent::TakeTerrainAhead() {
        return {};
    }

    bool ColliderComponent::IsThreeDimensionalOnly() const {
        return false;
    }

    void ColliderComponent::OnPropertyWritten(StringView field) {
        if (eastl::find(kFieldsOutsideTheShape.begin(), kFieldsOutsideTheShape.end(), field) != kFieldsOutsideTheShape.end()) {
            return;
        }
        if (_world != nullptr) {
            _world->ApplyChange(*this, {});
        }
        if (_world3D != nullptr) {
            _world3D->ApplyChange(*this, {});
        }
    }

    void ColliderComponent::ReportProblems(const SceneNode& node, ComponentProblems& problems) const {
        const PhysicsMaterial material = CheckMaterial(*this, problems);
        if (std::isnan(_hitActionMinSpeed)) {
            problems.Add(ContentSeverity::Warning, "hitActionMinSpeed", "'hitActionMinSpeed' is not a number: no hit sends 'hitAction'");
        } else if (_hitActionMinSpeed < 0.0f) {
            problems.Add(ContentSeverity::Warning, "hitActionMinSpeed", Format("'hitActionMinSpeed' is {}, below 0: it counts as 0", _hitActionMinSpeed));
        }
        const SceneNode* const bodyNode = FindBodyNode(node);
        const Scene* const scene = node.TryGetScene();
        const PhysicsWorldKind worldKind = FindWorldKind(scene);
        const SceneNode* const characterNode = worldKind != PhysicsWorldKind::TwoD ? FindCharacterNode(node) : nullptr;
        if (characterNode != nullptr) {
            if (characterNode == &node && (FindCharacterCollider(node) == this || !IsEnabled())) {
                ReportShape3D(*this, node, node, material, problems);
                if (const PhysicsWorld3D* const world = scene != nullptr ? scene->FindSystem<PhysicsWorld3D>() : nullptr) {
                    ReportUnknownLayers(*this, *world, problems);
                }
            } else {
                ReportLeftOutOfCharacter(problems);
            }
            return;
        }
        if (bodyNode == nullptr) {
            problems.Add(ContentSeverity::Warning, {}, "neither this node nor one above holds a RigidBodyComponent, so the collider takes no part");
        }
        // Without a body the geometry is checked as if the node had one of its own; a scale refused above the body is the body's finding
        const SceneNode& origin = bodyNode != nullptr ? *bodyNode : node;
        if (worldKind == PhysicsWorldKind::ThreeD || (worldKind == PhysicsWorldKind::None && IsThreeDimensionalOnly())) {
            ReportShape3D(*this, origin, node, material, problems);
            if (const PhysicsWorld3D* const world = scene != nullptr ? scene->FindSystem<PhysicsWorld3D>() : nullptr) {
                ReportUnknownLayers(*this, *world, problems);
            }
            return;
        }
        const PhysicsFrame above = ComposeAbove(origin).value_or(PhysicsFrame{});
        Optional<ColliderPlacement> placement = PlaceCollider(origin, above, node, _offset, FindUnitsPerMeter(node));
        if (!placement) {
            ReportUnevenPlacement2D(problems);
        } else if (CheckOffset(_offset, problems)) {
            const RigidBodyComponent* const body = FindBodyComponent(origin);
            placement->onDynamicBody = body != nullptr && body->GetBodyType() == RigidBodyType::Dynamic;
            ColliderShapeBuilder builder(*placement, problems);
            BuildShape(builder);
        }
        if (const PhysicsWorld2D* const world = scene != nullptr ? scene->FindSystem<PhysicsWorld2D>() : nullptr) {
            ReportUnknownLayers(*this, *world, problems);
        }
    }

    bool ColliderComponent::IsSpatial() const {
        return FindWorldKind(TryGetScene()) == PhysicsWorldKind::ThreeD;
    }

    void ColliderComponent::OnAttached() {
        if (Scene* const scene = GetNode().TryGetScene()) {
            _world = &scene->GetOrMakeSystem<PhysicsWorld2D>();
            _world->AddCollider(*this, {});
            _world3D = &scene->GetOrMakeSystem<PhysicsWorld3D>();
            _world3D->AddCollider(*this, {});
        }
    }

    void ColliderComponent::OnDetached() {
        if (_world != nullptr) {
            _world->RemoveCollider(*this, {});
            _world = nullptr;
        }
        if (_world3D != nullptr) {
            _world3D->RemoveCollider(*this, {});
            _world3D = nullptr;
        }
    }

}  // namespace BECore
