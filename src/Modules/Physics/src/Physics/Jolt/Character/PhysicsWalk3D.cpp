#include "PhysicsWalk3D.h"

// Jolt.h comes first: every other Jolt header relies on what it defines
// clang-format off
#include <Jolt/Jolt.h>
#include <Jolt/Physics/Character/CharacterVirtual.h>
// clang-format on
#include <EASTL/algorithm.h>
#include <Physics/Internal/PhysicsRules.h>
#include <Physics/Jolt/Navigation/PhysicsPath3DProbe.h>
#include <Physics/Jolt/PhysicsPose3D.h>
#include <Physics/Jolt/PhysicsWorld3DState.h>

namespace BECore {

    namespace {

        constexpr float kDefaultSpeedMetres = 4.0f;  // a second
        /// A point of the path this near is passed
        constexpr float kPointMetres = 0.05f;
        /// A walk that gets no nearer for this long, in game time, finds its path anew
        constexpr float kStuckSeconds = 1.0f;
        constexpr uint32_t kMaxReplans = 3;
        /// What counts as getting on; less for a walk so slow that it could not do it in time
        constexpr float kProgressMetres = 0.1f;
        constexpr float kSlowProgressPart = 0.25f;

        /// Where a character stands and how much room it takes, in metres
        struct Walker {
            JPH::Vec3 foot;
            float radius = 0.0f;
            float height = 0.0f;
        };

        Walker FindWalker(const PhysicsCharacterRecord3D& record) {
            const JPH::CharacterVirtual& character = *record.character;
            const JPH::AABox bounds = record.shape->GetLocalBounds();  // about the centre of mass
            const JPH::Vec3 half = bounds.GetExtent();
            const JPH::Vec3 middle = JPH::Vec3(character.GetPosition()) + character.GetRotation() * (record.shape->GetCenterOfMass() + bounds.GetCenter());
            Walker walker;
            walker.foot = middle - character.GetUp() * half.GetY();
            // With the room the character keeps to what is around it
            walker.radius = eastl::max(half.GetX(), half.GetZ()) + character.GetCharacterPadding();
            walker.height = 2.0f * half.GetY();
            return walker;
        }

        /// The way from @p from to @p to, without its height
        JPH::Vec3 Across(const JPH::Vec3& from, const JPH::Vec3& to) {
            const JPH::Vec3 way = to - from;
            return JPH::Vec3(way.GetX(), 0.0f, way.GetZ());
        }

        float FindLeft(const PhysicsCharacterWalk3D& walk, const JPH::Vec3& foot, float unitsPerMeter) {
            JPH::Vec3 at = foot;
            float left = 0.0f;
            for (size_t i = walk.next; i < walk.path.size(); ++i) {
                const JPH::Vec3 point = ToJolt(walk.path[i]) / unitsPerMeter;
                left += Across(at, point).Length();
                at = point;
            }
            return left;
        }

        /// A path from where the character stands, in place of the one it has, which stays empty where there is none; what the search says of how near
        /// it came
        Optional<float> Plan(PhysicsWorld3DState& state, PhysicsCharacterRecord3D& record) {
            PhysicsCharacterWalk3D& walk = record.walk;
            const float unitsPerMeter = state.built.unitsPerMeter;
            const Walker walker = FindWalker(record);
            PhysicsPathOptions options;
            options.radius = walker.radius * unitsPerMeter;
            options.height = walker.height * unitsPerMeter;
            options.stepHeight = record.values.stepHeight * unitsPerMeter;
            options.maxSlope = record.values.maxSlope;
            options.reach = walk.reach * unitsPerMeter;
            const ColliderTag3D* const tag = state.colliders.Get(*record.collider).tag.get();
            const Optional<float> nearest = FindPhysicsPath3D(state, ToVec3(walker.foot * unitsPerMeter), walk.target, options, tag, walk.path);
            // The first point is under the walker
            walk.next = walk.path.size() > 1 ? 1 : 0;
            walk.left = FindLeft(walk, walker.foot, unitsPerMeter);
            walk.idleSeconds = 0.0f;
            return nearest;
        }

        /// As the search takes a target for reached, with the reach of the walk
        bool HasArrived(const PhysicsCharacterRecord3D& record, const Walker& walker, const JPH::Vec3& target) {
            const float above = target.GetY() - walker.foot.GetY();
            return Across(walker.foot, target).Length() <= record.walk.reach && above >= -eastl::max(record.values.stepHeight, kPointMetres) && above <= walker.height;
        }

    }  // namespace

    std::expected<void, CharacterWalkRefusal> StartPhysicsWalk3D(PhysicsWorld3DState& state, PhysicsCharacterRecord3D& record, const Vec3& point, const CharacterWalkOptions& options) {
        StopPhysicsWalk3D(record.walk);
        if (record.character == nullptr || record.collider == nullptr) {
            return std::unexpected(CharacterWalkRefusal{CharacterWalkRefusalReason::NoCharacter, {}});
        }
        const float speed = options.speed / state.built.unitsPerMeter;
        const float reach = options.reach / state.built.unitsPerMeter;
        // Written so that a number that is not one fails
        if (!(speed >= 0.0f && speed <= PhysicsLimits::kMaxSpeed && reach >= 0.0f && reach <= PhysicsLimits::kMaxQueryMetres)) {
            return std::unexpected(CharacterWalkRefusal{CharacterWalkRefusalReason::BadOptions, {}});
        }
        PhysicsCharacterWalk3D& walk = record.walk;
        walk.target = point;
        walk.speed = speed > 0.0f ? speed : kDefaultSpeedMetres;
        walk.reach = reach > 0.0f ? reach : FindWalker(record).radius + kPathReachMarginMetres;
        walk.replans = 0;
        const Optional<float> nearest = Plan(state, record);
        if (walk.path.empty()) {
            return std::unexpected(CharacterWalkRefusal{CharacterWalkRefusalReason::NoPath, nearest});
        }
        walk.serial = ++state.lastWalkSerial;
        walk.state = CharacterWalkState::Walking;
        return {};
    }

    CharacterWalkProgress MakePhysicsWalkProgress3D(const PhysicsWorld3DState& state, const PhysicsCharacterWalk3D& walk) {
        return {walk.state, walk.serial, walk.reach * state.built.unitsPerMeter, walk.target};
    }

    void StopPhysicsWalk3D(PhysicsCharacterWalk3D& walk) {
        walk.state = CharacterWalkState::Idle;
        walk.path.clear();
        walk.next = 0;
    }

    JPH::Vec3 FindPhysicsWalkVelocity3D(const PhysicsWorld3DState& state, const PhysicsCharacterRecord3D& record, float deltaTime) {
        const PhysicsCharacterWalk3D& walk = record.walk;
        const JPH::Vec3 way = Across(FindWalker(record).foot, ToJolt(walk.path[walk.next]) / state.built.unitsPerMeter);
        const float length = way.Length();
        if (length <= 0.0f) {
            return JPH::Vec3::sZero();
        }
        // No farther than the point in this step
        return way * (eastl::min(walk.speed, length / deltaTime) / length);
    }

    void AdvancePhysicsWalk3D(PhysicsWorld3DState& state, PhysicsCharacterRecord3D& record, float deltaTime) {
        PhysicsCharacterWalk3D& walk = record.walk;
        if (walk.state != CharacterWalkState::Walking) {
            return;
        }
        const float unitsPerMeter = state.built.unitsPerMeter;
        const Walker walker = FindWalker(record);
        if (HasArrived(record, walker, ToJolt(walk.target) / unitsPerMeter)) {
            walk.state = CharacterWalkState::Arrived;
            return;
        }
        while (walk.next + 1 < walk.path.size() && Across(walker.foot, ToJolt(walk.path[walk.next]) / unitsPerMeter).Length() <= kPointMetres) {
            ++walk.next;
        }
        const float left = FindLeft(walk, walker.foot, unitsPerMeter);
        if (left < walk.left - eastl::min(kProgressMetres, kSlowProgressPart * walk.speed * kStuckSeconds)) {
            walk.left = left;
            walk.idleSeconds = 0.0f;
            return;
        }
        walk.idleSeconds += deltaTime;
        if (walk.idleSeconds < kStuckSeconds) {
            return;
        }
        // A search that finds nothing covers all the ground around the walker: it ends the walk, so a step pays for one at most
        if (walk.replans < kMaxReplans) {
            static_cast<void>(Plan(state, record));
            if (!walk.path.empty()) {
                ++walk.replans;
                return;
            }
        }
        walk.state = CharacterWalkState::Stuck;
    }

    void ShiftPhysicsWalk3D(PhysicsCharacterWalk3D& walk, const Vec3& offset) {
        for (Vec3& point : walk.path) {
            point = point - offset;
        }
        walk.target = walk.target - offset;
    }

}  // namespace BECore
