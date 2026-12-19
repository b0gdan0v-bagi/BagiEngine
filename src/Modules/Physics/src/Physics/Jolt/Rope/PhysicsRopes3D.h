#pragma once

// Jolt.h comes first: every other Jolt header relies on what it defines
// clang-format off
#include <Jolt/Jolt.h>
#include <Jolt/Math/Vec3.h>
// clang-format on
#include <BECore/Math/Vec3.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <Physics/Internal/PhysicsRules.h>
#include <Physics/Jolt/Rope/RopeSolver3D.h>
#include <cstdint>
#include <expected>

/**
 * @file PhysicsRopes3D.h
 * @brief The ropes of a 3D world: where their pins hold, when one is laid and what its component is told (`CLAUDE.md` of this folder)
 */

namespace BECore {

    class ComponentProblems;
    class RopeComponent;
    class Scene;
    class SceneNode;
    struct PhysicsWorld3DState;
    struct RopePin;

    /// Why a RopeComponent has no rope; a pin refusal of a rope that is there leaves that end where it was
    CORE_ENUM(PhysicsRopeRefusal, uint8_t, None, TwoDimensional, NoStartNode, NoEndNode, BadStartPin, BadEndPin, NoLength)

    /// Where a pin holds its end, in metres
    struct PhysicsRopeHold3D {
        JPH::Vec3 position = JPH::Vec3::sZero();
        JPH::Vec3 axis = -JPH::Vec3::sAxisY();  // the way a clamped end leaves it, a unit vector
    };

    struct PhysicsRopeRecord3D {
        RopeComponent* component = nullptr;
        RopeSolver3D solver;                                    // holds the rope while `laid`
        Vector<Vec3> particles;                                 // of the last step, in scene units; empty while there is no rope
        PhysicsRopeValues3D values;                             // as last checked
        Array<bool, 2> pinned{};                                // which ends it was laid with
        Array<JPH::Vec3, 2> held{};                             // where the pins last held, in metres
        uint32_t laidSegments = 0;                              // of the values it was laid with
        float laidLength = 0.0f;                                // as laidSegments
        float restLength = 0.0f;                                // of the whole rope, in metres
        PhysicsRopeRefusal refused = PhysicsRopeRefusal::None;  // what was last logged
        bool stale = true;                                      // written since the values were checked
        bool laid = false;
    };

    /**
     * @brief Where @p pin, whose `node` is not empty, holds its end below @p root, the root of its scene; @p end is 0 for the start
     *
     * @p segmentBuffer is scratch: a caller that keeps it allocates nothing once it holds the longest name.
     */
    [[nodiscard]] std::expected<PhysicsRopeHold3D, PhysicsRopeRefusal> ResolveRopePin3D(SceneNode& root, const RopePin& pin, size_t end, float unitsPerMeter, String& segmentBuffer);

    /// Lays what is to be laid and steps every rope of an enabled component, after the bodies of the step were written into their nodes
    void StepPhysicsRopes3D(PhysicsWorld3DState& state, Scene& scene, float deltaTime);

    /// Takes the rope of @p record away; it is laid anew by a later step
    void UnlayPhysicsRope3D(PhysicsRopeRecord3D& record);

    /// The findings about what the pins and the length of @p component name; without @p scene (a node file) no path can be checked
    void CheckRopePins3D(const RopeComponent& component, Scene* scene, const PhysicsRopeValues3D& values, float unitsPerMeter, ComponentProblems& problems);

    /// For a person, why there is no rope; @p refusal is not None
    [[nodiscard]] String DescribeRopeRefusal3D(PhysicsRopeRefusal refusal);

}  // namespace BECore
