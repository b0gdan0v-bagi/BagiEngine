#include "RopeCollision3D.h"

// Jolt.h comes first: every other Jolt header relies on what it defines
// clang-format off
#include <Jolt/Jolt.h>
#include <Jolt/Physics/Body/Body.h>
#include <Jolt/Physics/Body/BodyFilter.h>
#include <Jolt/Physics/Collision/CollideShape.h>
#include <Jolt/Physics/Collision/NarrowPhaseQuery.h>
#include <Jolt/Physics/Collision/Shape/SphereShape.h>
#include <Jolt/Physics/PhysicsSystem.h>
// clang-format on
#include <EASTL/sort.h>
#include <Physics/Jolt/PhysicsWorld3DState.h>
#include <Physics/Jolt/Query/QueriedColliders3D.h>

namespace BECore {

    namespace {

        /// A rope pushes no body, so a dynamic one, which would not give way, is no obstacle to it
        class UndynamicBodyFilter final : public JPH::BodyFilter {
        public:
            bool ShouldCollideLocked(const JPH::Body& body) const override {
                return !body.IsDynamic();
            }
        };

        class ObstacleCollector final : public JPH::TransformedShapeCollector {
        public:
            ObstacleCollector(const QueriedColliders3D& colliders, Vector<RopeObstacle3D>& obstacles) : _colliders(colliders), _obstacles(obstacles) {}

            void AddHit(const JPH::TransformedShape& shape) override {
                if (_colliders.Find(shape.mBodyID, shape.mSubShapeIDCreator.GetID()) != nullptr) {
                    _obstacles.push_back({shape, shape.GetWorldSpaceBounds()});
                }
            }

        private:
            const QueriedColliders3D& _colliders;
            Vector<RopeObstacle3D>& _obstacles;
        };

        class ContactCollector final : public JPH::CollideShapeCollector {
        public:
            explicit ContactCollector(Vector<RopeContact3D>& contacts) : _contacts(contacts) {}

            void AddHit(const JPH::CollideShapeResult& result) override {
                _contacts.push_back({result.mSubShapeID2.GetValue(), (-result.mPenetrationAxis).NormalizedOr(JPH::Vec3::sAxisY()), result.mPenetrationDepth});
            }

        private:
            Vector<RopeContact3D>& _contacts;
        };

    }  // namespace

    void RopeObstacles3D::Gather(const PhysicsWorld3DState& state, const JPH::AABox& reach, Span<const PoolString> layers) {
        _obstacles.clear();
        const QueriedColliders3D colliders(state, layers);
        ObstacleCollector collector(colliders, _obstacles);
        const UndynamicBodyFilter bodies;
        state.world.GetSystem().GetNarrowPhaseQueryNoLock().CollectTransformedShapes(reach, collector, JPH::BroadPhaseLayerFilter(), JPH::ObjectLayerFilter(), bodies);
        // The order the broad phase answers in depends on how its tree was built
        eastl::sort(_obstacles.begin(), _obstacles.end(), [](const RopeObstacle3D& left, const RopeObstacle3D& right) {
            if (left.shape.mBodyID != right.shape.mBodyID) {
                return left.shape.mBodyID < right.shape.mBodyID;
            }
            return left.shape.mSubShapeIDCreator.GetID().GetValue() < right.shape.mSubShapeIDCreator.GetID().GetValue();
        });
    }

    JPH::Vec3 RopeObstacles3D::PushOut(const JPH::Vec3& point, float radius) {
        JPH::Vec3 push = JPH::Vec3::sZero();
        if (_obstacles.empty()) {
            return push;
        }
        const JPH::Vec3 extent = JPH::Vec3::sReplicate(radius);
        const JPH::AABox box(point - extent, point + extent);
        JPH::SphereShape sphere(radius);
        sphere.SetEmbedded();  // so that no reference Jolt takes of it can free it
        ContactCollector collector(_contacts);

        for (const RopeObstacle3D& obstacle : _obstacles) {
            if (!obstacle.bounds.Overlaps(box)) {
                continue;
            }
            _contacts.clear();
            obstacle.shape.CollideShape(&sphere, JPH::Vec3::sReplicate(1.0f), JPH::RMat44::sTranslation(JPH::RVec3(point)), JPH::CollideShapeSettings(), JPH::RVec3(point), collector);
            eastl::sort(_contacts.begin(), _contacts.end(), [](const RopeContact3D& left, const RopeContact3D& right) { return left.sub < right.sub; });
            for (const RopeContact3D& contact : _contacts) {
                // Only what the pushes before it left of the overlap: two triangles of one face would else push twice as far
                const float left = contact.depth - push.Dot(contact.normal);
                if (left > 0.0f) {
                    push += contact.normal * left;
                }
            }
        }
        return push;
    }

}  // namespace BECore
