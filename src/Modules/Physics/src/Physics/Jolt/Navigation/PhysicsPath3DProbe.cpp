#include "PhysicsPath3DProbe.h"

// Jolt.h comes first: every other Jolt header relies on what it defines
// clang-format off
#include <Jolt/Jolt.h>
#include <Jolt/Physics/Body/Body.h>
#include <Jolt/Physics/Body/BodyFilter.h>
#include <Jolt/Physics/Collision/CastResult.h>
#include <Jolt/Physics/Collision/NarrowPhaseQuery.h>
#include <Jolt/Physics/Collision/RayCast.h>
#include <Jolt/Physics/Collision/Shape/CapsuleShape.h>
#include <Jolt/Physics/Collision/Shape/SphereShape.h>
#include <Jolt/Physics/Collision/ShapeCast.h>
#include <Jolt/Physics/PhysicsSystem.h>
// clang-format on
#include <BECore/Profiler/Profiler.h>
#include <EASTL/algorithm.h>
#include <Generated/PhysicsPath3D.gen.hpp>
#include <Physics/Components/ColliderComponent.h>
#include <Physics/Internal/PhysicsRules.h>
#include <Physics/Jolt/ColliderTag3D.h>
#include <Physics/Jolt/Navigation/NavSearch3D.h>
#include <Physics/Jolt/PhysicsPose3D.h>
#include <Physics/Jolt/PhysicsWorld3DState.h>
#include <Physics/Jolt/Query/QueriedColliders3D.h>
#include <Physics/PhysicsWorld3D.h>
#include <cfloat>
#include <cmath>

namespace BECore {

    namespace {

        constexpr float kMinCellMetres = 0.1f;
        constexpr float kMaxCellMetres = 4.0f;
        /// How far past the radius of the walker the default reach goes
        constexpr float kReachMarginMetres = 0.5f;
        /// What a walker of no step height still gets over, as the padding and the round bottom of a character do
        constexpr float kMinRiseMetres = 0.05f;
        /// The casts start and end this far out, so that a surface exactly at a limit is met
        constexpr float kProbeMarginMetres = 0.01f;
        /// How far off a point that looks steep the ground is asked again: a ray on the edge of a box may be told the normal of its side
        constexpr float kEdgeNudgeMetres = 0.005f;
        /// The swept capsule is this much thinner than the walker, which may stand against a wall
        constexpr float kSweepSlackMetres = 0.01f;
        /// A move is cut into no more points than this for each cell of its length, however steep the slope and low the step
        constexpr float kMaxPiecesPerCell = 16.0f;

        /// What is in the way of a walker or under its feet: the colliders of static and kinematic bodies, those of no character
        class PathColliders final : public JPH::BodyFilter {
        public:
            PathColliders(const PhysicsWorld3DState& state, Span<const PoolString> layers, const ColliderTag3D* walker) : _state(state), _colliders(state, layers), _walker(walker) {}

            bool ShouldCollideLocked(const JPH::Body& body) const override {
                return !body.IsDynamic();
            }

            [[nodiscard]] bool Contains(const JPH::BodyID& body, const JPH::SubShapeID& sub) const {
                const ColliderComponent* const collider = _colliders.Find(body, sub);
                // A character's inner body is kinematic and tagged as its collider is
                if (collider == nullptr || _state.colliders.Get(*collider).character != nullptr) {
                    return false;
                }
                return _walker == nullptr || Meets(*_walker, *_state.colliders.Get(*collider).tag);
            }

        private:
            const PhysicsWorld3DState& _state;
            QueriedColliders3D _colliders;
            const ColliderTag3D* _walker = nullptr;
        };

        /// The nearest surface of a ray down, of two equally near the lower (body, sub shape)
        class GroundCollector final : public JPH::CastRayCollector {
        public:
            explicit GroundCollector(const PathColliders& colliders) : _colliders(colliders) {}

            void AddHit(const JPH::RayCastResult& result) override {
                const uint32_t id = result.mBodyID.GetIndexAndSequenceNumber();
                const uint32_t shape = result.mSubShapeID2.GetValue();
                const bool nearer = !found || result.mFraction < fraction || (result.mFraction == fraction && (id != body ? id < body : shape < sub));
                if (!nearer || !_colliders.Contains(result.mBodyID, result.mSubShapeID2)) {
                    return;
                }
                found = true;
                fraction = result.mFraction;
                body = id;
                sub = shape;
                // Just past it, so that an equally near one is still reported
                UpdateEarlyOutFraction(eastl::min(GetEarlyOutFraction(), eastl::max(std::nextafter(fraction, FLT_MAX), FLT_MIN)));
            }

            bool found = false;
            float fraction = 0.0f;
            uint32_t body = 0;
            uint32_t sub = 0;

        private:
            const PathColliders& _colliders;
        };

        class BlockedCollector final : public JPH::CastShapeCollector {
        public:
            explicit BlockedCollector(const PathColliders& colliders) : _colliders(colliders) {}

            void AddHit(const JPH::ShapeCastResult& result) override {
                if (_colliders.Contains(result.mBodyID2, result.mSubShapeID2)) {
                    blocked = true;
                    ForceEarlyOut();
                }
            }

            bool blocked = false;

        private:
            const PathColliders& _colliders;
        };

        class PathProbe final : public INavProbe3D {
        public:
            /// @p swept is carried with its centre @p centre above the ground
            PathProbe(const PhysicsWorld3DState& state, const PathColliders& colliders, const JPH::Shape& swept, float centre, float minNormalY)
                : _system(state.world.GetSystem()), _colliders(colliders), _swept(swept), _centre(centre), _minNormalY(minNormalY) {}

            Optional<float> FindGround(float x, float z, float top, float bottom) override {
                const Optional<Surface> surface = CastDown(x, z, top, bottom);
                if (!surface) {
                    return {};
                }
                if (surface->walkable) {
                    return surface->height;
                }
                for (const float nudge : {kEdgeNudgeMetres, -kEdgeNudgeMetres}) {
                    const Optional<Surface> beside = CastDown(x + nudge, z + nudge, top, bottom);
                    if (beside && beside->walkable && std::abs(beside->height - surface->height) <= kProbeMarginMetres) {
                        return beside->height;
                    }
                }
                return {};
            }

            bool IsClear(const Vec3& from, const Vec3& to) override {
                const JPH::Vec3 start(from.x, from.y + _centre, from.z);
                const JPH::Vec3 end(to.x, to.y + _centre, to.z);
                const JPH::RShapeCast cast(&_swept, JPH::Vec3::sReplicate(1.0f), JPH::RMat44::sTranslation(JPH::RVec3(start)), end - start);
                JPH::ShapeCastSettings settings;
                // As a CharacterVirtual does: an overlap at the start and the back of a triangle stop too
                settings.mBackFaceModeConvex = JPH::EBackFaceMode::CollideWithBackFaces;
                settings.mBackFaceModeTriangles = JPH::EBackFaceMode::CollideWithBackFaces;
                BlockedCollector collector(_colliders);
                _system.GetNarrowPhaseQueryNoLock().CastShape(cast, settings, JPH::RVec3::sZero(), collector, JPH::BroadPhaseLayerFilter(), JPH::ObjectLayerFilter(), _colliders);
                return !collector.blocked;
            }

        private:
            struct Surface {
                float height = 0.0f;
                bool walkable = false;  // its normal is within the slope
            };

            /// The first surface down the vertical; empty for none and for a start inside a solid, where there is something where the walker would stand
            [[nodiscard]] Optional<Surface> CastDown(float x, float z, float top, float bottom) const {
                const JPH::Vec3 start(x, top + kProbeMarginMetres, z);
                const JPH::Vec3 down(0.0f, bottom - top - 2.0f * kProbeMarginMetres, 0.0f);
                GroundCollector collector(_colliders);
                _system.GetNarrowPhaseQueryNoLock().CastRay(JPH::RRayCast(JPH::RVec3(start), down), JPH::RayCastSettings(), collector, JPH::BroadPhaseLayerFilter(), JPH::ObjectLayerFilter(),
                                                            _colliders);
                if (!collector.found || collector.fraction <= 0.0f) {
                    return {};
                }
                const JPH::Vec3 point = start + down * collector.fraction;
                JPH::SubShapeID sub;
                sub.SetValue(collector.sub);
                const JPH::Body& body = *_system.GetBodyLockInterfaceNoLock().TryGetBody(JPH::BodyID(collector.body));
                return Surface{point.GetY(), body.GetWorldSpaceSurfaceNormal(sub, JPH::RVec3(point)).GetY() >= _minNormalY};
            }

            const JPH::PhysicsSystem& _system;
            const PathColliders& _colliders;
            const JPH::Shape& _swept;
            float _centre = 0.0f;
            float _minNormalY = 0.0f;
        };

        // Each of the two is written so that a number that is not one fails

        bool IsWithin(float value, float least, float most) {
            return value >= least && value <= most;
        }

        bool IsAbove(float value, float least, float most) {
            return value > least && value <= most;
        }

        bool IsQueryable(const Vec3& metres) {
            constexpr float kMost = PhysicsLimits::kMaxQueryMetres;
            return IsWithin(metres.x, -kMost, kMost) && IsWithin(metres.y, -kMost, kMost) && IsWithin(metres.z, -kMost, kMost);
        }

        /// The walker of the options, in metres
        struct PathWalker {
            float radius = 0.0f;
            float height = 0.0f;
            float maxSlope = 0.0f;  // in degrees
        };

        /// Calls @p body with the shape that is swept along a path and the height of its centre over the ground. It is the walker raised by what it
        /// steps over, so that the ground of a slope or a step does not stop it
        template <typename TBody>
        void WithSweptShape(const PathWalker& walker, float maxRise, float cosine, const TBody& body) {
            // A ball of this radius on the steepest ground is this far above it, at the least
            const float overSlope = walker.radius * (1.0f / cosine - 1.0f) + kSweepSlackMetres;
            const float raise = eastl::max(maxRise, eastl::min(overSlope, 0.5f * walker.height));
            const float radius = eastl::max(walker.radius - kSweepSlackMetres, PhysicsLimits::kMinShapeMetres);
            const float top = eastl::max(walker.height, raise + 2.0f * radius);
            const float half = 0.5f * (top - raise) - radius;
            const auto call = [&body, centre = 0.5f * (raise + top)](JPH::Shape& shape) {
                shape.SetEmbedded();  // on the stack, so that no reference Jolt takes of it can free it
                body(shape, centre);
            };
            if (half < PhysicsLimits::kMinShapeMetres) {
                JPH::SphereShape sphere(radius);
                call(sphere);
            } else {
                JPH::CapsuleShape capsule(half, radius);
                call(capsule);
            }
        }

    }  // namespace

    Optional<float> FindPhysicsPath3D(PhysicsWorld3DState& state, const Vec3& from, const Vec3& to, const PhysicsPathOptions& options, const ColliderTag3D* walker, Vector<Vec3>& out) {
        out.clear();
        if (!state.world.IsBuilt()) {
            return {};
        }
        BE_PROFILE_SCOPE("FindPhysicsPath3D");
        const float unitsPerMeter = state.built.unitsPerMeter;
        const Vec3 start = from / unitsPerMeter;
        const Vec3 target = to / unitsPerMeter;
        const float radius = options.radius / unitsPerMeter;
        const float height = options.height / unitsPerMeter;
        const float stepHeight = options.stepHeight / unitsPerMeter;
        const float reach = options.reach / unitsPerMeter;
        const float cellSize = options.cellSize / unitsPerMeter;
        if (!IsQueryable(start) || !IsQueryable(target) || !IsAbove(radius, 0.0f, PhysicsLimits::kMaxMetres) || !IsAbove(height, 0.0f, PhysicsLimits::kMaxMetres) ||
            !IsWithin(stepHeight, 0.0f, PhysicsLimits::kMaxMetres) || !IsAbove(options.maxSlope, 0.0f, PhysicsLimits::kMaxQueryMetres) || !IsWithin(reach, 0.0f, PhysicsLimits::kMaxQueryMetres) ||
            !IsWithin(cellSize, 0.0f, PhysicsLimits::kMaxQueryMetres)) {
            return {};
        }
        PathWalker body;
        body.radius = eastl::max(radius, PhysicsLimits::kMinShapeMetres);
        body.height = height;
        body.maxSlope = eastl::min(options.maxSlope, PhysicsLimits::kMaxSlopeDegrees);
        // Jolt's trigonometry, not libm's: the same bits on every platform
        const float slope = JPH::DegreesToRadians(body.maxSlope);
        const float cosine = JPH::Cos(slope);
        const float tangent = JPH::Sin(slope) / cosine;

        NavRequest3D request;
        request.from = start;
        request.to = target;
        request.cell = eastl::clamp(cellSize > 0.0f ? cellSize : body.radius, kMinCellMetres, kMaxCellMetres);
        request.reach = reach > 0.0f ? reach : body.radius + kReachMarginMetres;
        request.maxRise = eastl::max(stepHeight, kMinRiseMetres);
        // Points so near that the steepest slope rises no more than a step from one to the next: a higher ledge shows, a ramp passes
        request.piece = eastl::clamp(request.maxRise / tangent, request.cell / kMaxPiecesPerCell, request.cell);
        request.height = height;
        request.below = height + request.maxRise;

        const PathColliders colliders(state, options.layers, walker);
        Optional<float> nearest;
        WithSweptShape(body, request.maxRise, cosine, [&](const JPH::Shape& shape, float centre) {
            PathProbe probe(state, colliders, shape, centre, cosine);
            nearest = state.navSearch.Find(request, probe, out);
        });
        for (Vec3& point : out) {
            point = point * unitsPerMeter;
        }
        if (nearest) {
            *nearest *= unitsPerMeter;
        }
        return nearest;
    }

    void PhysicsWorld3D::FindPath(const Vec3& from, const Vec3& to, const Optional<PhysicsPathOptions>& options, Vector<Vec3>& out) const {
        static const PhysicsPathOptions kDefaults;
        static_cast<void>(FindPhysicsPath3D(*_state, from, to, options ? *options : kDefaults, nullptr, out));
    }

}  // namespace BECore
