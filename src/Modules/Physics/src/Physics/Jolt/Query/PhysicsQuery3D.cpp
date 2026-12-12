// The queries of PhysicsWorld3D (`Physics/Jolt/Query/CLAUDE.md`)

// Jolt.h comes first: every other Jolt header relies on what it defines
// clang-format off
#include <Jolt/Jolt.h>
#include <Jolt/Physics/Body/Body.h>
#include <Jolt/Physics/Body/BodyFilter.h>
#include <Jolt/Physics/Collision/CastResult.h>
#include <Jolt/Physics/Collision/CollideShape.h>
#include <Jolt/Physics/Collision/NarrowPhaseQuery.h>
#include <Jolt/Physics/Collision/RayCast.h>
#include <Jolt/Physics/Collision/Shape/BoxShape.h>
#include <Jolt/Physics/Collision/Shape/CapsuleShape.h>
#include <Jolt/Physics/Collision/Shape/SphereShape.h>
#include <Jolt/Physics/Collision/ShapeCast.h>
#include <Jolt/Physics/PhysicsSystem.h>
// clang-format on
#include <BECore/Scene/SceneNode.h>
#include <EASTL/algorithm.h>
#include <EASTL/sort.h>
#include <Physics/Components/ColliderComponent.h>
#include <Physics/Components/RigidBodyComponent.h>
#include <Physics/Internal/PhysicsRules.h>
#include <Physics/Jolt/ColliderTag3D.h>
#include <Physics/Jolt/PhysicsPose3D.h>
#include <Physics/Jolt/PhysicsWorld3DState.h>
#include <Physics/PhysicsWorld3D.h>
#include <cfloat>
#include <cmath>

namespace BECore {

    namespace {

        /// Which shapes a query reports: those of a collider that is still there, switched on and in a wanted layer
        class QueriedColliders {
        public:
            QueriedColliders(const PhysicsWorld3DState& state, const PhysicsQueryFilter& filter)
                : _bodies(state.world.GetSystem().GetBodyLockInterfaceNoLock()), _layers(state.layers.FindMask(filter.layers)), _anyLayer(filter.layers.empty()) {}

            /// Null for a shape the query does not report
            [[nodiscard]] ColliderComponent* Find(const JPH::BodyID& body, const JPH::SubShapeID& sub) const {
                const JPH::Body* const found = _bodies.TryGetBody(body);
                const ColliderTag3D* const tag = found != nullptr ? FindColliderTag3D(*found, sub) : nullptr;
                if (tag == nullptr || tag->collider == nullptr || !tag->collider->IsEnabled() || (!_anyLayer && (tag->category & _layers) == 0)) {
                    return nullptr;
                }
                return tag->collider;
            }

        private:
            const JPH::BodyLockInterface& _bodies;
            uint64_t _layers = 0;
            bool _anyLayer = false;
        };

        /// Leaves out the body of the node a query names
        class IgnoredBodyFilter final : public JPH::BodyFilter {
        public:
            explicit IgnoredBodyFilter(const SceneNode* node) : _node(node) {}

            bool ShouldCollideLocked(const JPH::Body& body) const override {
                return _node == nullptr || &reinterpret_cast<const RigidBodyComponent*>(static_cast<uintptr_t>(body.GetUserData()))->GetNode() != _node;
            }

        private:
            const SceneNode* _node = nullptr;
        };

        /// The order of the hits: the nearer first, of two equally near the lower (body, sub shape)
        bool IsNearer(const PhysicsQueryRawHit3D& left, const PhysicsQueryRawHit3D& right) {
            if (left.fraction != right.fraction) {
                return left.fraction < right.fraction;
            }
            return left.body != right.body ? left.body < right.body : left.sub < right.sub;
        }

        /// Keeps @p hit in @p nearest when it is the nearer one, and lets the collector skip what is farther
        template <typename TCollector>
        void KeepNearest(TCollector& collector, Optional<PhysicsQueryRawHit3D>& nearest, const PhysicsQueryRawHit3D& hit) {
            if (!nearest || IsNearer(hit, *nearest)) {
                nearest = hit;
                // Just past it, so that an equally near one is still reported
                collector.UpdateEarlyOutFraction(eastl::min(collector.GetEarlyOutFraction(), eastl::max(std::nextafter(hit.fraction, FLT_MAX), FLT_MIN)));
            }
        }

        class NearestRayCollector final : public JPH::CastRayCollector {
        public:
            explicit NearestRayCollector(const QueriedColliders& colliders) : _colliders(colliders) {}

            void AddHit(const JPH::RayCastResult& result) override {
                if (ColliderComponent* const collider = _colliders.Find(result.mBodyID, result.mSubShapeID2)) {
                    KeepNearest(*this, nearest, {result.mFraction, result.mBodyID.GetIndexAndSequenceNumber(), result.mSubShapeID2.GetValue(), collider});
                }
            }

            Optional<PhysicsQueryRawHit3D> nearest;

        private:
            const QueriedColliders& _colliders;
        };

        class AllRayCollector final : public JPH::CastRayCollector {
        public:
            AllRayCollector(const QueriedColliders& colliders, Vector<PhysicsQueryRawHit3D>& hits) : _colliders(colliders), _hits(hits) {}

            void AddHit(const JPH::RayCastResult& result) override {
                if (ColliderComponent* const collider = _colliders.Find(result.mBodyID, result.mSubShapeID2)) {
                    _hits.push_back({result.mFraction, result.mBodyID.GetIndexAndSequenceNumber(), result.mSubShapeID2.GetValue(), collider});
                }
            }

        private:
            const QueriedColliders& _colliders;
            Vector<PhysicsQueryRawHit3D>& _hits;
        };

        class NearestShapeCollector final : public JPH::CastShapeCollector {
        public:
            /// @p against is the normal of a hit that Jolt finds no axis for: that against the cast
            NearestShapeCollector(const QueriedColliders& colliders, const JPH::Vec3& against) : _colliders(colliders), _against(against) {}

            void AddHit(const JPH::ShapeCastResult& result) override {
                if (ColliderComponent* const collider = _colliders.Find(result.mBodyID2, result.mSubShapeID2)) {
                    KeepNearest(*this, nearest,
                                {result.mFraction, result.mBodyID2.GetIndexAndSequenceNumber(), result.mSubShapeID2.GetValue(), collider, 0.0f, ToVec3(result.mContactPointOn2),
                                 ToVec3((-result.mPenetrationAxis).NormalizedOr(_against))});
                }
            }

            Optional<PhysicsQueryRawHit3D> nearest;

        private:
            const QueriedColliders& _colliders;
            JPH::Vec3 _against;
        };

        class AllOverlapCollector final : public JPH::CollideShapeCollector {
        public:
            AllOverlapCollector(const QueriedColliders& colliders, Vector<PhysicsQueryRawHit3D>& hits) : _colliders(colliders), _hits(hits) {}

            void AddHit(const JPH::CollideShapeResult& result) override {
                if (ColliderComponent* const collider = _colliders.Find(result.mBodyID2, result.mSubShapeID2)) {
                    _hits.push_back({0.0f, result.mBodyID2.GetIndexAndSequenceNumber(), result.mSubShapeID2.GetValue(), collider, result.mPenetrationDepth, ToVec3(result.mContactPointOn2),
                                     ToVec3((-result.mPenetrationAxis).NormalizedOr(JPH::Vec3::sAxisY()))});
                }
            }

        private:
            const QueriedColliders& _colliders;
            Vector<PhysicsQueryRawHit3D>& _hits;
        };

        /// Leaves one hit of each collider, the nearest and of those the deepest, in the order of the hits
        void KeepNearestPerCollider(Vector<PhysicsQueryRawHit3D>& hits) {
            eastl::sort(hits.begin(), hits.end(), [](const PhysicsQueryRawHit3D& left, const PhysicsQueryRawHit3D& right) {
                if (left.collider != right.collider) {
                    return eastl::less<const ColliderComponent*>()(left.collider, right.collider);
                }
                return left.depth != right.depth ? left.depth > right.depth : IsNearer(left, right);
            });
            hits.erase(eastl::unique(hits.begin(), hits.end(), [](const PhysicsQueryRawHit3D& left, const PhysicsQueryRawHit3D& right) { return left.collider == right.collider; }), hits.end());
            eastl::sort(hits.begin(), hits.end(), &IsNearer);
        }

        /// False for a point too far for a query, or not a number
        bool IsQueryable(const JPH::Vec3& metres) {
            return std::abs(metres.GetX()) <= PhysicsLimits::kMaxQueryMetres && std::abs(metres.GetY()) <= PhysicsLimits::kMaxQueryMetres && std::abs(metres.GetZ()) <= PhysicsLimits::kMaxQueryMetres;
        }

        /// The segment of a cast, as Jolt takes it and as the hits are told of
        struct QuerySegment {
            JPH::Vec3 start;      // in metres
            JPH::Vec3 step;       // to the end, in metres
            JPH::Vec3 from;       // the start in scene units
            JPH::Vec3 delta;      // to the end, in scene units
            float length = 0.0f;  // of delta
        };

        /// Empty without a built world, for ends that cannot be queried and for a segment of no length
        Optional<QuerySegment> MakeSegment(const PhysicsWorld3DState& state, const Vec3& from, const Vec3& to) {
            if (!state.world.IsBuilt()) {
                return {};
            }
            QuerySegment segment;
            segment.from = ToJolt(from);
            segment.delta = ToJolt(to) - segment.from;
            segment.start = segment.from / state.built.unitsPerMeter;
            const JPH::Vec3 end = ToJolt(to) / state.built.unitsPerMeter;
            segment.step = end - segment.start;
            if (!IsQueryable(segment.start) || !IsQueryable(end) || segment.step.LengthSq() == 0.0f) {
                return {};
            }
            segment.length = segment.delta.Length();
            return segment;
        }

        /// The collider and the nodes of @p raw, whose body is in the world
        PhysicsQueryHit MakeHit(const JPH::Body& body, const PhysicsQueryRawHit3D& raw) {
            PhysicsQueryHit hit;
            hit.collider = raw.collider;
            hit.node = &raw.collider->GetNode();
            hit.bodyNode = &reinterpret_cast<const RigidBodyComponent*>(static_cast<uintptr_t>(body.GetUserData()))->GetNode();
            return hit;
        }

        PhysicsQueryHit MakeRayHit(const PhysicsWorld3DState& state, const QuerySegment& segment, const PhysicsQueryRawHit3D& raw) {
            const JPH::Body& body = *state.world.GetSystem().GetBodyLockInterfaceNoLock().TryGetBody(JPH::BodyID(raw.body));
            PhysicsQueryHit hit = MakeHit(body, raw);
            hit.point = ToVec3(segment.from + segment.delta * raw.fraction);
            hit.distance = segment.length * raw.fraction;
            JPH::SubShapeID sub;
            sub.SetValue(raw.sub);
            // A ray that starts inside met no surface
            hit.normal = ToVec3(raw.fraction > 0.0f ? body.GetWorldSpaceSurfaceNormal(sub, JPH::RVec3(segment.start + segment.step * raw.fraction)) : -segment.step.Normalized());
            return hit;
        }

        /// The hit of a shape query, its distance 0
        PhysicsQueryHit MakeShapeHit(const PhysicsWorld3DState& state, const PhysicsQueryRawHit3D& raw) {
            PhysicsQueryHit hit = MakeHit(*state.world.GetSystem().GetBodyLockInterfaceNoLock().TryGetBody(JPH::BodyID(raw.body)), raw);
            hit.point = raw.point * state.built.unitsPerMeter;
            hit.normal = raw.normal;
            return hit;
        }

        /// A size of a query shape in metres: empty for one that is not a positive number or is beyond kMaxMetres, and no less than Jolt holds here
        Optional<float> ToQuerySize(float size, float unitsPerMeter) {
            const float metres = size / unitsPerMeter;
            // Written so that a number that is not one fails the test
            if (!(metres > 0.0f && metres <= PhysicsLimits::kMaxMetres)) {
                return {};
            }
            return eastl::max(metres, PhysicsLimits::kMinShapeMetres);
        }

        /// Calls @p body with the Jolt shape of @p shape, which lives on the stack; not at all for sizes that make none
        template <typename TBody>
        void WithJoltShape(const PhysicsQueryShape& shape, float unitsPerMeter, const TBody& body) {
            const auto call = [&body](JPH::Shape& built) {
                built.SetEmbedded();  // so that no reference Jolt takes of it can free it
                body(built);
            };
            if (shape.kind == PhysicsQueryShapeKind::Box) {
                const Optional<float> x = ToQuerySize(0.5f * shape.size.x, unitsPerMeter);
                const Optional<float> y = ToQuerySize(0.5f * shape.size.y, unitsPerMeter);
                const Optional<float> z = ToQuerySize(0.5f * shape.size.z, unitsPerMeter);
                if (x && y && z) {
                    // Jolt lowers its rounding of the edges for a thinner box, so no positive size is asserted on
                    JPH::BoxShape box(JPH::Vec3(*x, *y, *z));
                    call(box);
                }
                return;
            }
            const Optional<float> radius = ToQuerySize(shape.radius, unitsPerMeter);
            if (!radius) {
                return;
            }
            float half = 0.0f;  // of the segment of a capsule
            if (shape.kind == PhysicsQueryShapeKind::Capsule) {
                const float height = shape.height / unitsPerMeter;
                if (!(height >= 0.0f && height <= PhysicsLimits::kMaxMetres)) {
                    return;
                }
                half = 0.5f * height - *radius;
            }
            if (half < PhysicsLimits::kMinShapeMetres) {
                JPH::SphereShape sphere(*radius);
                call(sphere);
            } else {
                JPH::CapsuleShape capsule(half, *radius);
                call(capsule);
            }
        }

        void CastRay(const PhysicsWorld3DState& state, const QuerySegment& segment, const PhysicsQueryFilter& filter, JPH::CastRayCollector& collector) {
            const IgnoredBodyFilter ignored(filter.ignoreBody);
            state.world.GetSystem().GetNarrowPhaseQueryNoLock().CastRay(JPH::RRayCast(JPH::RVec3(segment.start), segment.step), JPH::RayCastSettings(), collector, JPH::BroadPhaseLayerFilter(),
                                                                        JPH::ObjectLayerFilter(), ignored);
        }

    }  // namespace

    Optional<PhysicsQueryHit> PhysicsWorld3D::RayCast(const Vec3& from, const Vec3& to, const PhysicsQueryFilter& filter) const {
        const PhysicsWorld3DState& state = *_state;
        const Optional<QuerySegment> segment = MakeSegment(state, from, to);
        if (!segment) {
            return {};
        }
        const QueriedColliders colliders(state, filter);
        NearestRayCollector collector(colliders);
        CastRay(state, *segment, filter, collector);
        if (!collector.nearest) {
            return {};
        }
        return MakeRayHit(state, *segment, *collector.nearest);
    }

    void PhysicsWorld3D::RayCastAll(const Vec3& from, const Vec3& to, const PhysicsQueryFilter& filter, Vector<PhysicsQueryHit>& out) const {
        out.clear();
        PhysicsWorld3DState& state = *_state;
        const Optional<QuerySegment> segment = MakeSegment(state, from, to);
        if (!segment) {
            return;
        }
        state.queryHits.clear();
        const QueriedColliders colliders(state, filter);
        AllRayCollector collector(colliders, state.queryHits);
        CastRay(state, *segment, filter, collector);
        KeepNearestPerCollider(state.queryHits);
        for (const PhysicsQueryRawHit3D& raw : state.queryHits) {
            out.push_back(MakeRayHit(state, *segment, raw));
        }
    }

    Optional<PhysicsQueryHit> PhysicsWorld3D::ShapeCast(const PhysicsQueryShape& shape, const Vec3& from, const Vec3& to, const PhysicsQueryFilter& filter) const {
        const PhysicsWorld3DState& state = *_state;
        const Optional<QuerySegment> segment = MakeSegment(state, from, to);
        if (!segment) {
            return {};
        }
        const QueriedColliders colliders(state, filter);
        NearestShapeCollector collector(colliders, -segment->step.Normalized());
        WithJoltShape(shape, state.built.unitsPerMeter, [&](const JPH::Shape& jolt) {
            const JPH::RShapeCast cast(&jolt, JPH::Vec3::sReplicate(1.0f), JPH::RMat44::sRotationTranslation(ToJoltRotation(shape.rotation), JPH::RVec3(segment->start)), segment->step);
            JPH::ShapeCastSettings settings;
            // A cast that starts in overlap is a hit whichever way it goes, with the axis that leads out
            settings.mBackFaceModeConvex = JPH::EBackFaceMode::CollideWithBackFaces;
            settings.mReturnDeepestPoint = true;
            const IgnoredBodyFilter ignored(filter.ignoreBody);
            state.world.GetSystem().GetNarrowPhaseQueryNoLock().CastShape(cast, settings, JPH::RVec3::sZero(), collector, JPH::BroadPhaseLayerFilter(), JPH::ObjectLayerFilter(), ignored);
        });
        if (!collector.nearest) {
            return {};
        }
        PhysicsQueryHit hit = MakeShapeHit(state, *collector.nearest);
        hit.distance = segment->length * collector.nearest->fraction;
        return hit;
    }

    void PhysicsWorld3D::Overlap(const PhysicsQueryShape& shape, const Vec3& center, const PhysicsQueryFilter& filter, Vector<PhysicsQueryHit>& out) const {
        out.clear();
        PhysicsWorld3DState& state = *_state;
        if (!state.world.IsBuilt()) {
            return;
        }
        const JPH::Vec3 position = ToJolt(center) / state.built.unitsPerMeter;
        if (!IsQueryable(position)) {
            return;
        }
        state.queryHits.clear();
        const QueriedColliders colliders(state, filter);
        AllOverlapCollector collector(colliders, state.queryHits);
        WithJoltShape(shape, state.built.unitsPerMeter, [&](const JPH::Shape& jolt) {
            const IgnoredBodyFilter ignored(filter.ignoreBody);
            state.world.GetSystem().GetNarrowPhaseQueryNoLock().CollideShape(&jolt, JPH::Vec3::sReplicate(1.0f),
                                                                             JPH::RMat44::sRotationTranslation(ToJoltRotation(shape.rotation), JPH::RVec3(position)), JPH::CollideShapeSettings(),
                                                                             JPH::RVec3::sZero(), collector, JPH::BroadPhaseLayerFilter(), JPH::ObjectLayerFilter(), ignored);
        });
        KeepNearestPerCollider(state.queryHits);
        for (const PhysicsQueryRawHit3D& raw : state.queryHits) {
            out.push_back(MakeShapeHit(state, raw));
        }
    }

}  // namespace BECore
