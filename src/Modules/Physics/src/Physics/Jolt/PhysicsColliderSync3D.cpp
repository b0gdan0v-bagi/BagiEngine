#include "PhysicsColliderSync3D.h"

#include <BECore/Scene/SceneNode.h>
#include <Physics/Components/ColliderComponent.h>
#include <Physics/Components/RigidBodyComponent.h>
#include <Physics/Jolt/PhysicsWorld3DState.h>

namespace BECore {

    namespace {

        void Report(PhysicsColliderRecord3D& record, const ComponentProblems& problems) {
            const bool found = !problems.GetAll().empty();
            if (found && !record.reported) {
                LogPhysicsProblems(*record.component, problems);
            }
            record.reported = found;
        }

        void MakeShape(PhysicsWorld3DState& state, PhysicsColliderRecord3D& record, const ColliderPlacement3D& placement, PoolString modelPath) {
            ColliderComponent& component = *record.component;
            ComponentProblems problems;
            record.material = CheckMaterial(component, problems);
            if (record.tag == nullptr) {
                record.tag = MakeUnique<ColliderTag3D>();
            }
            record.tag->collider = &component;
            record.tag->category = state.layers.GetBit(component.GetCollisionLayer());
            record.tag->mask = state.layers.GetMask(component.GetCollisionMask());
            ColliderShapeBuilder3D builder(placement, record.material.density, problems);
            builder.SetLeafUserData(reinterpret_cast<uint64_t>(record.tag.get()));
            if (!modelPath.Empty()) {
                builder.SetModel(LoadColliderModel3D(modelPath), modelPath, state.modelShapes);
            }
            if (CheckOffset(component.GetOffset(), problems)) {
                component.BuildShape(builder);
                if (!builder.WasAsked()) {
                    ReportFlatShape3D(problems);
                }
            }
            Report(record, problems);
            // A sensor's shape stays out of its body's, so that it adds no mass and pushes nothing
            const bool sensor = component.IsSensor();
            record.shape = sensor ? JPH::ShapeRefC() : builder.GetShape();
            record.sensorShape = sensor ? builder.GetShape() : JPH::ShapeRefC();
        }

        void Sync(PhysicsWorld3DState& state, PhysicsColliderRecord3D& record) {
            const ColliderComponent& component = *record.component;
            PhysicsBodyRecord3D* const owner = record.owner != nullptr ? &state.bodies.Get(*record.owner) : nullptr;
            if (owner == nullptr || !component.IsEnabled() || owner->refused != PhysicsBodyRefusal::None) {
                record.shape = nullptr;
                record.sensorShape = nullptr;
                record.stale = true;
                return;
            }
            Optional<ColliderPlacement3D> placement = PlaceCollider3D(record.owner->GetNode(), owner->seen.above, component.GetNode(), component.GetOffset(), state.built.unitsPerMeter);
            if (!placement) {
                record.shape = nullptr;
                record.sensorShape = nullptr;
                record.stale = true;
                // Asked at every step while it lasts, which then allocates nothing
                if (!record.reported) {
                    ComponentProblems problems;
                    ReportUnevenPlacement3D(problems);
                    Report(record, problems);
                }
                return;
            }
            placement->onDynamicBody = record.owner->GetBodyType() == RigidBodyType::Dynamic;
            // Compared at every step, so a model that was swapped under the renderer, or one that failed to load, is looked at again only then
            const PoolString modelPath = component.GetModelPath(component.GetNode());
            if (record.stale || modelPath != record.modelPath || !(*placement == record.built)) {
                record.stale = false;
                record.built = *placement;
                record.modelPath = modelPath;
                MakeShape(state, record, *placement, modelPath);
            }
            if (record.shape != nullptr) {
                if (owner->nextShapes.empty()) {
                    owner->material = record.material;
                }
                owner->nextShapes.push_back(record.shape);
            }
            if (record.sensorShape != nullptr) {
                ++owner->nextSensors;
            }
        }

    }  // namespace

    void SyncPhysicsColliders3D(PhysicsWorld3DState& state) {
        bool layersUsed = false;
        for (PhysicsColliderRecord3D& record : state.colliders.GetAll()) {
            Sync(state, record);
            if (record.shape != nullptr) {
                const ColliderComponent& component = *record.component;
                layersUsed = layersUsed || !component.GetCollisionLayer().Empty() || !component.GetCollisionMask().empty();
            }
        }
        state.listener.SetLayersUsed(layersUsed);
        // What no collider asked for in this pass goes, and the models it held with it
        state.modelShapes.Prune();
    }

}  // namespace BECore
