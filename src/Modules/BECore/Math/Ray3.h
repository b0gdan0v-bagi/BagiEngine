#pragma once

#include <BECore/Math/Vec3.h>
#include <BECore/Types/Types.h>
#include <algorithm>
#include <cmath>
#include <limits>

namespace BECore {

    /// A half line from `origin` along `direction`, which need not be a unit vector: a parameter counts in lengths of it, so an affine map of
    /// both keeps the parameter of every point
    struct Ray3 {
        Vec3 origin;
        Vec3 direction;  ///< not zero

        [[nodiscard]] constexpr Vec3 PointAt(float t) const {
            return origin + direction * t;
        }

        /**
         * @brief The parameter at which the line of the ray enters the box from -@p halfExtents to @p halfExtents; a half extent of 0 makes it
         * a rectangle.
         *
         * Empty when the line misses the box, or the whole box is behind the origin. Negative when the origin is inside.
         */
        [[nodiscard]] Optional<float> EnterBox(const Vec3& halfExtents) const {
            return ThroughBox(halfExtents).Ahead();
        }

        /// As EnterBox(), for a box whose edges and corners are rounded with @p radius, from 0 to the smallest of @p halfExtents
        [[nodiscard]] Optional<float> EnterRoundedBox(const Vec3& halfExtents, float radius) const {
            const Optional<float> box = EnterBox(halfExtents);
            if (!box || !(radius > 0.0f)) {
                return box;
            }
            // The shape is the union of the box stretched to each pair of its sides, a cylinder at each edge and a ball at each corner. It
            // is convex, so the line is inside it from the first way into one of them to the last way out of one
            Interval inside = Interval::None();
            Ray3 ray = *this;
            Vec3 half = halfExtents;
            Vec3 core = halfExtents - Vec3{radius, radius, radius};
            // Each turn renames the axes, so what is written along z covers all three
            for (int turn = 0; turn < 3; ++turn) {
                inside.Join(ray.ThroughBox({core.x, core.y, half.z}));
                for (const float x : {-core.x, core.x}) {
                    for (const float y : {-core.y, core.y}) {
                        Interval edge = ThroughBall({ray.origin.x - x, ray.origin.y - y, 0.0f}, {ray.direction.x, ray.direction.y, 0.0f}, radius);
                        edge.Clip(ThroughSlab(ray.origin.z, ray.direction.z, core.z));
                        inside.Join(edge);
                    }
                }
                ray = {{ray.origin.y, ray.origin.z, ray.origin.x}, {ray.direction.y, ray.direction.z, ray.direction.x}};
                half = {half.y, half.z, half.x};
                core = {core.y, core.z, core.x};
            }
            for (const float x : {-core.x, core.x}) {
                for (const float y : {-core.y, core.y}) {
                    for (const float z : {-core.z, core.z}) {
                        inside.Join(ThroughBall(ray.origin - Vec3{x, y, z}, ray.direction, radius));
                    }
                }
            }
            return inside.Ahead();
        }

        /// As EnterBox(), for the ellipsoid that fills the box, whose half extents are all above 0
        [[nodiscard]] Optional<float> EnterEllipsoid(const Vec3& halfExtents) const {
            // A unit ball in the space the half extents stretch, which keeps the parameter of every point
            return ThroughBall({origin.x / halfExtents.x, origin.y / halfExtents.y, origin.z / halfExtents.z}, {direction.x / halfExtents.x, direction.y / halfExtents.y, direction.z / halfExtents.z},
                               1.0f)
                .Ahead();
        }

    private:
        /// The parameters at which the line is inside a convex solid; the whole line as made
        struct Interval {
            float enter = -std::numeric_limits<float>::infinity();
            float leave = std::numeric_limits<float>::infinity();

            [[nodiscard]] static Interval None() {
                return {std::numeric_limits<float>::infinity(), -std::numeric_limits<float>::infinity()};
            }

            [[nodiscard]] bool IsEmpty() const {
                return !(enter <= leave);
            }

            /// Keeps what is in both
            void Clip(const Interval& other) {
                enter = std::max(enter, other.enter);
                leave = std::min(leave, other.leave);
            }

            /// Takes in @p other too; the two are parts of one convex solid
            void Join(const Interval& other) {
                if (!other.IsEmpty()) {
                    enter = std::min(enter, other.enter);
                    leave = std::max(leave, other.leave);
                }
            }

            /// Where the ray meets the solid: not one the line misses or that is all behind the origin
            [[nodiscard]] Optional<float> Ahead() const {
                if (IsEmpty() || leave < 0.0f) {
                    return std::nullopt;
                }
                return enter;
            }
        };

        /// Between the planes at -@p half and @p half, for a line that is at @p from and moves by @p step across them
        [[nodiscard]] static Interval ThroughSlab(float from, float step, float half) {
            if (step == 0.0f) {
                return std::abs(from) <= half ? Interval{} : Interval::None();
            }
            const float first = (-half - from) / step;
            const float second = (half - from) / step;
            return {std::min(first, second), std::max(first, second)};
        }

        [[nodiscard]] Interval ThroughBox(const Vec3& halfExtents) const {
            Interval inside = ThroughSlab(origin.x, direction.x, halfExtents.x);
            inside.Clip(ThroughSlab(origin.y, direction.y, halfExtents.y));
            inside.Clip(ThroughSlab(origin.z, direction.z, halfExtents.z));
            return inside;
        }

        /// Inside the ball of @p radius at zero, for a line that is at @p from and moves by @p step; with both flat in one axis, a cylinder
        [[nodiscard]] static Interval ThroughBall(const Vec3& from, const Vec3& step, float radius) {
            // Measured from the point of the line nearest the middle, which keeps its precision for a small ball far from the origin
            const float speed = step.LengthSquared();
            const float nearest = speed > 0.0f ? -Dot(from, step) / speed : 0.0f;
            const float room = radius * radius - (from + step * nearest).LengthSquared();
            if (!(room >= 0.0f)) {
                return Interval::None();
            }
            if (!(speed > 0.0f)) {
                return Interval{};
            }
            const float reach = std::sqrt(room / speed);
            return {nearest - reach, nearest + reach};
        }
    };

}  // namespace BECore
