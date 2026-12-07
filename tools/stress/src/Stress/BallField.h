#pragma once

#include <BECore/Math/Rect.h>
#include <BECore/Math/Vec2.h>
#include <BECore/Types/Types.h>
#include <Stress/SpriteField.h>
#include <Stress/StressSettings.h>
#include <cstdint>

namespace BECore::Stress {

    /// The radius of a ball in metres, the same at every count, so that Box2D never works at a size it is not made for
    inline constexpr float kBallRadiusMetres = 0.1f;
    /// In scene units; few balls get it instead of filling their part of the box
    inline constexpr float kMaxBallRadius = 30.0f;
    /// The part of the area of the box that the balls cover together
    inline constexpr float kBallFill = 0.35f;
    /// How far the inside of the walls of the scene `StressPhysics` is from the sides of the view, and from its top and bottom
    inline constexpr float kBoxMarginX = 160.0f;
    inline constexpr float kBoxMarginY = 130.0f;
    /// From the centre of a ball as it is laid to that of its neighbour, in radii: a gap no contact reaches across
    inline constexpr float kBallPitch = 2.5f;
    /// The balls of one column of the settled mode, standing on each other: few, so that it comes to rest at once
    inline constexpr uint32_t kColumnBalls = 3;
    /// The thickness of a shelf of the settled mode, and the room between the top ball of a column and the shelf above, in radii
    inline constexpr float kShelfRadii = 0.5f;
    inline constexpr float kShelfGapRadii = 0.5f;
    /// The shake of the box repeats after so many fixed steps
    inline constexpr uint32_t kShakePeriodSteps = 60;
    /// How far the shake goes from where the box stands, in radii of a ball: within the margins of the box at the largest radius
    inline constexpr float kShakeRadiiX = 3.0f;
    inline constexpr float kShakeRadiiY = 2.0f;
    inline constexpr uint32_t kBallTextureSide = 32;

    /**
     * @brief The size of the balls of the scene `StressPhysics` and where they are laid, from the count and the view alone
     *
     * The balls get smaller as the count grows, and the scale of the physics world follows them (kBallRadiusMetres).
     */
    class BallField {
    public:
        BallField() = default;
        BallField(uint32_t count, const FieldView& view);

        /// The inside of the walls, in scene units
        [[nodiscard]] const Rect& GetBox() const {
            return _box;
        }

        /// Of a ball, in scene units
        [[nodiscard]] float GetRadius() const {
            return _radius;
        }

        [[nodiscard]] float GetUnitsPerMeter() const {
            return _radius / kBallRadiusMetres;
        }

        /**
         * @brief The centre of ball @p index, from the floor up
         *
         * Shaken: rows, every other one half a place to the side, no two balls touching. Settled: columns of kColumnBalls balls that rest on a
         * shelf, no column touching another or a wall, so that each is an island of the physics world and sleeps on its own.
         */
        [[nodiscard]] Vec2 PlaceOf(uint32_t index, StressPhysicsMode mode) const;

        /// The shelves that @p balls balls stand on in the settled mode
        [[nodiscard]] uint32_t GetShelfCount(uint32_t balls) const;

        /// Shelf @p level, counted from the floor, where the lowest one lies
        [[nodiscard]] Rect GetShelf(uint32_t level) const;

    private:
        Rect _box;
        float _radius = kMaxBallRadius;
        uint32_t _columns = 1;
    };

    /// Where the shaken box is after @p step fixed steps, from where it stands: a closed path of kShakePeriodSteps steps
    Vec2 ShakeOffset(uint64_t step, float radius);

    /// The RGBA8 pixels (red first, rows from the top) of a ball: a disc with a spoke, which shows its turn
    Vector<uint8_t> MakeBallPixels(uint32_t side);

}  // namespace BECore::Stress
