#pragma once

#include <BECore/Math/Vec3.h>
#include <Stress/StressSettings.h>
#include <cstdint>

namespace BECore::Stress {

    /// The box of the scene `StressPhysics3D`, in metres: the world's scale stays one unit per metre, so the field sizes the objects and not the world (Jolt is made for metres)
    inline constexpr float kBoxHalfExtent3D = 12.0f;  // from the centre to the inside of a wall, on X and on Z
    inline constexpr float kBoxHeight3D = 16.0f;      // from the top of the floor to the top of the walls
    /// The floor's top is at y = 0 and the walls stand on it, so the objects and the models of the scene share one origin
    inline constexpr float kBoxWallThickness3D = 1.0f;  // thick: the shake moves the box less than a radius a step, and so no object passes a wall
    /// The objects of one count are laid in the lower part of the box, so a pile that is shaken has room above it
    inline constexpr float kFillHeight3D = 8.0f;
    inline constexpr float kMaxObjectRadius3D = 1.0f;
    /// From the centre of an object to that of its neighbour on a layer, and in the shaken lattice from a layer to the next, in radii: a gap no contact reaches across
    inline constexpr float kObjectPitch3D = 2.5f;
    /// From the top of one shelf to the top of the next in the settled mode, in radii: an object, the room above it and a shelf
    inline constexpr float kShelfPitch3D = 3.0f;
    inline constexpr float kShelfThickness3D = 0.5f;  // in radii
    /// The half sizes of the shapes in radii: no shape reaches farther than an object's radius from its centre along an axis, so a pitch of more than two radii leaves a gap
    inline constexpr float kBoxHalfSide3D = 0.8f;
    inline constexpr float kCapsuleRadius3D = 0.5f;
    inline constexpr float kCapsuleLength3D = 2.0f;  // end to end, in radii
    /// The reach of `assets/models/physics_gem.glb` from its origin, in metres: the hull is scaled by an object's radius over it
    inline constexpr float kGemReach3D = 0.5f;
    /// The highest point of `assets/models/physics_floor.glb` over the plane y = 0 (make_physics_models.py): with the mesh floor the objects and the shelves are laid that much higher
    inline constexpr float kFloorRise3D = 0.6f;
    /// The shake of the box repeats after so many fixed steps: slower than the 2D one, because nothing closes the box from above and a floor that rises fast throws the pile out of it
    inline constexpr uint32_t kShakePeriodSteps3D = 120;
    /// How far the shake goes from where the box stands, in radii of an object; a step of the closed path stays under one radius
    inline constexpr float kShakeRadiiX3D = 1.5f;
    inline constexpr float kShakeRadiiY3D = 0.5f;
    inline constexpr float kShakeRadiiZ3D = 1.0f;

    /**
     * @brief The size of the objects of the scene `StressPhysics3D` and where they are laid, from the count alone
     *
     * Objects get smaller as the count grows so that their layers reach `kFillHeight3D`. Shaken, the layers of a lattice stand above the floor, every
     * other layer half a place to the side; settled, each layer stands on a shelf (a layer 0 on the floor itself), and no object touches another or a
     * wall, so each is an island of the physics world and sleeps on its own.
     */
    class BallField3D {
    public:
        BallField3D() = default;
        explicit BallField3D(uint32_t count);

        /// Of the sphere, and the reach of every other shape from its centre along an axis, in metres
        [[nodiscard]] float GetRadius() const {
            return _radius;
        }

        /// The centre of object @p index, in the box's own frame: x and z from the middle of the floor, y from the top of the floor
        [[nodiscard]] Vec3 PlaceOf(uint32_t index, StressPhysicsMode mode) const;

        /// The shelves that @p objects objects stand on in the settled mode; level 0 is the floor and has none, so a count that fits one layer has none
        [[nodiscard]] uint32_t GetShelfCount(uint32_t objects) const;

        /// The height of the top of shelf @p level (1 and up) over the floor
        [[nodiscard]] float GetShelfTop(uint32_t level) const;

        /// The objects of one layer, along X and along Z
        [[nodiscard]] uint32_t GetPlacesPerLayer() const {
            return _places * _places;
        }

    private:
        float _radius = kMaxObjectRadius3D;
        uint32_t _places = 1;  // along one side of a layer
    };

    /// The shape of object @p index: @p shape itself, and for `Mixed` a repeating table of every kind but `Mixed` (a hull, a capsule, a box and a sphere in turn)
    StressPhysicsShape ShapeOf(uint32_t index, StressPhysicsShape shape);

    /// Where the shaken box is after @p step fixed steps, from where it stands: a closed path of kShakePeriodSteps3D steps
    Vec3 ShakeOffset3D(uint64_t step, float radius);

}  // namespace BECore::Stress
