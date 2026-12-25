#include "PhysicsColliderShapes3D.h"

#include <BECore/Scene/SceneNode.h>
#include <Physics/Components/CharacterControllerComponent.h>
#include <Physics/Components/ColliderComponent.h>
#include <Physics/Components/RigidBodyComponent.h>
#include <Physics/Jolt/Character/PhysicsCharacters3D.h>
#include <Physics/Jolt/JoltRuntime.h>
#include <Physics/Jolt/PhysicsWorld3DState.h>

namespace BECore {

    namespace {

        /// Makes the preview shape of @p record anew where what it was made for is no longer so
        void UpdatePreview(PhysicsWorld3DState& state, PhysicsColliderRecord3D& record, const ColliderPlacement3D& placement) {
            const ColliderComponent& collider = *record.component;
            PhysicsColliderPreview3D& preview = record.preview;
            const PoolString modelPath = collider.GetModelPath(collider.GetNode());
            ColliderGround3D ground = ReadColliderGround3D(collider);
            if (!preview.stale && modelPath == preview.modelPath && ground == preview.ground && placement == preview.placement) {
                return;
            }
            JoltRuntime::EnsureTypes();
            // A file that does not load is not kept by the resource manager and is logged at each try, so only a new path tries it again
            if (modelPath != preview.modelPath || (preview.stale && preview.model)) {
                preview.model = LoadColliderModel3D(modelPath);
            }
            preview.stale = false;
            preview.placement = placement;
            preview.modelPath = modelPath;
            preview.ground = std::move(ground);
            preview.shape = nullptr;
            ComponentProblems problems;  // content_validate and the step tell of them
            if (!CheckOffset(collider.GetOffset(), problems)) {
                return;
            }
            ColliderShapeBuilder3D builder(placement, collider.GetDensity());
            if (!modelPath.Empty()) {
                builder.SetModel(preview.model, modelPath, state.previewShapes);
                state.previewModelsAsked = true;
            }
            collider.BuildShape(builder);
            preview.shape = builder.GetShape();
        }

        /// The shape of a character where its node stands it; empty for a collider that is not the one the character takes, and where there is no character
        Optional<PhysicsPlacedShape3D> PlaceCharacterShape(PhysicsWorld3DState& state, PhysicsColliderRecord3D& record, const SceneNode& node, float unitsPerMeter) {
            const CharacterControllerComponent& character = *FindCharacterComponent(node);
            const ColliderComponent& collider = *record.component;
            if (!character.IsEnabled()) {
                return {};
            }
            const PhysicsCharacterCheck3D check = CheckCharacter3D(character, node, unitsPerMeter);
            if (check.refusal != PhysicsCharacterRefusal::None || check.collider != &collider) {
                return {};
            }
            const Optional<PhysicsBodyPlace3D> placed = PlaceBodyWithoutWorld3D(node, false, unitsPerMeter);
            if (!placed) {
                return {};
            }
            const JPH::Shape* shape = nullptr;
            if (!state.world.IsBuilt()) {
                const Optional<ColliderPlacement3D> placement = PlaceCollider3D(node, placed->above, node, collider.GetOffset(), unitsPerMeter);
                if (!placement) {
                    return {};
                }
                UpdatePreview(state, record, *placement);
                shape = record.preview.shape.GetPtr();
            } else if (record.character == &character) {
                shape = record.shape.GetPtr();
            }
            if (shape == nullptr) {
                return {};
            }
            return PhysicsPlacedShape3D{shape, placed->pose, nullptr};
        }

    }  // namespace

    Optional<PhysicsPlacedShape3D> PlaceColliderShape3D(PhysicsWorld3DState& state, PhysicsColliderRecord3D& record, float unitsPerMeter) {
        const ColliderComponent* const collider = record.component;
        if (collider == nullptr || !collider->IsEnabled()) {
            return {};
        }
        // Asked of the tree: the owner the record remembers may have left since the last step
        if (const SceneNode* const characterNode = FindCharacterNode(collider->GetNode())) {
            return PlaceCharacterShape(state, record, *characterNode, unitsPerMeter);
        }
        const SceneNode* const bodyNode = FindBodyNode(collider->GetNode());
        if (bodyNode == nullptr) {
            return {};
        }
        const RigidBodyComponent& body = *FindBodyComponent(*bodyNode);
        const bool dynamic = body.GetBodyType() == RigidBodyType::Dynamic;
        const Optional<PhysicsBodyPlace3D> placed = body.IsEnabled() ? PlaceBodyWithoutWorld3D(*bodyNode, dynamic, unitsPerMeter) : Optional<PhysicsBodyPlace3D>{};
        if (!placed) {
            return {};
        }
        const JPH::Shape* shape = nullptr;
        if (!state.world.IsBuilt()) {
            Optional<ColliderPlacement3D> placement = PlaceCollider3D(*bodyNode, placed->above, collider->GetNode(), collider->GetOffset(), unitsPerMeter);
            if (!placement) {
                return {};
            }
            placement->onDynamicBody = dynamic;
            PlaceOnGround3D(*placement, ReadColliderGround3D(*collider), body.GetBodyType(), placed->pose.rotation);
            UpdatePreview(state, record, *placement);
            shape = record.preview.shape.GetPtr();
        } else if (record.owner == &body) {  // a record's shape is placed in the body of its owner of the last step
            shape = record.shape != nullptr ? record.shape.GetPtr() : record.sensorShape.GetPtr();
        }
        if (shape == nullptr) {
            return {};
        }
        return PhysicsPlacedShape3D{shape, placed->pose, &body};
    }

    void PrunePhysicsPreview3D(PhysicsWorld3DState& state) {
        if (!state.previewModelsAsked) {
            return;
        }
        state.previewModelsAsked = false;
        // The cache drops what nobody asked for, as after a sync: a cook that an unchanged shape came from stays
        for (const PhysicsColliderRecord3D& record : state.colliders.GetAll()) {
            if (record.component != nullptr && record.preview.model) {
                state.previewShapes.Keep(*record.preview.model, record.preview.placement.MetresPerUnit());
            }
        }
        state.previewShapes.Prune();
    }

    void ReleasePhysicsPreview3D(PhysicsWorld3DState& state) {
        for (PhysicsColliderRecord3D& record : state.colliders.GetAll()) {
            record.preview = {};
        }
        state.previewShapes = {};
        state.previewModelsAsked = false;
    }

}  // namespace BECore
