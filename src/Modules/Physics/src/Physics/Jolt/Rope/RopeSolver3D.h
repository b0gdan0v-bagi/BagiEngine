#pragma once

// Jolt.h comes first: every other Jolt header relies on what it defines
// clang-format off
#include <Jolt/Jolt.h>
#include <Jolt/Geometry/AABox.h>
#include <Jolt/Math/Vec3.h>
// clang-format on
#include <BECore/Types/Types.h>
#include <BECore/Utils/FunctionRef.h>

/**
 * @file RopeSolver3D.h
 * @brief A chain of particles that keeps the lengths of its segments: a rope, with nothing of a scene in it (`CLAUDE.md` of this folder)
 */

namespace BECore {

    /// What one step of a rope is made with, in metres and seconds
    struct RopeStep3D {
        JPH::Vec3 gravity = JPH::Vec3::sZero();
        float seconds = 0.0f;
        float stiffness = 0.0f;  // towards straight: 0 none, 1 the most the solver gives
        float damping = 0.0f;    // the share of its speed a particle loses in a second
        float friction = 0.0f;   // against what the collider pushed it out of, as Coulomb's
    };

    /// How far to move a particle, or the middle of a segment, standing at @p point to take it out of what it is in; zero when it is in nothing
    using RopeCollider3D = FunctionRef<JPH::Vec3(const JPH::Vec3& point)>;

    /**
     * @brief Particles in metres joined into a chain, stepped with position based dynamics (XPBD) in fixed substeps
     *
     * Lay() allocates, nothing after it does. The same calls give the same bits.
     */
    class RopeSolver3D {
    public:
        static constexpr int kSubsteps = 16;

        /// One particle at each of @p points, at rest and free; segment i keeps @p restLengths [i], whatever the distance between its two points
        void Lay(Span<const JPH::Vec3> points, Span<const float> restLengths);

        /// Holds @p particle: the next step takes it to @p target over its substeps, whatever the rest of the chain does
        void Pin(uint32_t particle, const JPH::Vec3& target);
        void Unpin(uint32_t particle);

        /// Moves the chain by @p by, what it was and what it is pulled to with it, so no speed comes of it
        void Translate(const JPH::Vec3& by);

        /**
         * @brief Pins the particle @p end, the first or the last one; a clamped end also pins its neighbour one segment away along @p axis, so
         * that the chain leaves it that way
         *
         * A call without @p axis lets the neighbour of a clamp go again.
         */
        void HoldEnd(uint32_t end, const JPH::Vec3& target, const Optional<JPH::Vec3>& axis = {});
        void ReleaseEnd(uint32_t end);

        /// A box around everywhere a particle may be asked about by the collider of a Step() of @p step, with @p margin around it; a collider
        /// gathers its obstacles by it
        [[nodiscard]] JPH::AABox GetReach(const RopeStep3D& step, float margin) const;

        void Step(const RopeStep3D& step, RopeCollider3D collide);

        [[nodiscard]] Span<const JPH::Vec3> GetPositions() const {
            return {_positions.data(), _positions.size()};
        }

        [[nodiscard]] bool IsPinned(uint32_t particle) const {
            return _inverseMasses[particle] == 0.0f;
        }

    private:
        /// Of an end of the chain: which end @p particle is
        [[nodiscard]] size_t EndSlot(uint32_t particle) const;
        void ReleaseClamp(uint32_t end);

        void Integrate(const RopeStep3D& step, float substep, float share);
        void StretchToPins();
        void Bend(float compliance, bool backwards);
        void SolveLengths();
        void Collide(float friction, RopeCollider3D collide);
        void Push(uint32_t particle, const JPH::Vec3& push, float friction);

        Vector<JPH::Vec3> _positions;
        Vector<JPH::Vec3> _previous;
        Vector<JPH::Vec3> _targets;     // of the pinned particles
        Vector<JPH::Vec3> _sources;     // where the pinned particles stood when the step began
        Vector<float> _inverseMasses;   // 0 of a pinned particle, 1 of a free one
        Vector<float> _restLengths;     // of the segments
        Vector<float> _lengths;         // what the segments keep in this substep: longer than at rest between pins placed too far apart
        Vector<JPH::Vec3> _directions;  // of the segments, scratch of SolveLengths()
        Vector<float> _upper;           // scratch of SolveLengths()
        Vector<float> _lambdas;         // scratch of SolveLengths()
        Array<bool, 2> _clamped{};      // the first and the last particle hold their neighbour
    };

}  // namespace BECore
