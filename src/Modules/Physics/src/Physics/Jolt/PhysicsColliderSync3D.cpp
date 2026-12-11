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

        void MakeShape(PhysicsColliderRecord3D& record, const ColliderPlacement3D& placement) {
            const ColliderComponent& component = *record.component;
            ComponentProblems problems;
            record.material = CheckMaterial(component, problems);
            ColliderShapeBuilder3D builder(placement, record.material.density, problems);
            if (component.IsSensor()) {
                ReportSensorWithoutShape3D(problems);
            } else if (CheckOffset(component.GetOffset(), problems)) {
                component.BuildShape(builder);
                if (!builder.WasAsked()) {
                    ReportFlatShape3D(problems);
                }
            }
            Report(record, problems);
            record.shape = builder.GetShape();
        }

        void Sync(PhysicsWorld3DState& state, PhysicsColliderRecord3D& record) {
            const ColliderComponent& component = *record.component;
            PhysicsBodyRecord3D* const owner = record.owner != nullptr ? &state.bodies.Get(*record.owner) : nullptr;
            if (owner == nullptr || !component.IsEnabled() || owner->refused != PhysicsBodyRefusal::None) {
                record.shape = nullptr;
                record.stale = true;
                return;
            }
            const Optional<ColliderPlacement3D> placement = PlaceCollider3D(record.owner->GetNode(), owner->seen.above, component.GetNode(), component.GetOffset(), state.built.unitsPerMeter);
            if (!placement) {
                record.shape = nullptr;
                record.stale = true;
                // Asked at every step while it lasts, which then allocates nothing
                if (!record.reported) {
                    ComponentProblems problems;
                    ReportUnevenPlacement3D(problems);
                    Report(record, problems);
                }
                return;
            }
            if (record.stale || !(*placement == record.built)) {
                record.stale = false;
                record.built = *placement;
                MakeShape(record, *placement);
            }
            if (record.shape != nullptr) {
                if (owner->nextShapes.empty()) {
                    owner->material = record.material;
                }
                owner->nextShapes.push_back(record.shape);
            }
        }

    }  // namespace

    void SyncPhysicsColliders3D(PhysicsWorld3DState& state) {
        for (PhysicsColliderRecord3D& record : state.colliders.GetAll()) {
            Sync(state, record);
        }
    }

}  // namespace BECore
