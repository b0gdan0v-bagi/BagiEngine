#pragma once

// Jolt.h comes first: every other Jolt header relies on what it defines
// clang-format off
#include <Jolt/Jolt.h>
#include <Jolt/Math/Quat.h>
#include <Jolt/Math/Vec3.h>
// clang-format on
#include <BECore/Math/Mat4.h>
#include <BECore/Math/Vec3.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <Physics/Components/RopeComponent.h>
#include <Physics/Internal/PhysicsRules.h>
#include <Physics/Jolt/PhysicsPose3D.h>
#include <Physics/Jolt/Rope/RopeSkinOutput3D.h>
#include <Physics/Jolt/Rope/RopeSolver3D.h>
#include <cstdint>
#include <expected>

/**
 * @file PhysicsRopes3D.h
 * @brief The ropes of a 3D world: where their pins hold, when one is laid and what its component is told (`CLAUDE.md` of this folder)
 */

namespace BECore {

    class ComponentProblems;
    class Scene;
    class SceneNode;
    struct PhysicsWorld3DState;

    /// Why a RopeComponent has no rope; a pin refusal of a rope that is there leaves that end where it was
    CORE_ENUM(PhysicsRopeRefusal, uint8_t, None, TwoDimensional, NoStartNode, NoEndNode, NoStartJoint, NoEndJoint, BadStartPin, BadEndPin, BadJoints, NoLength)

    /// Where a pin holds its end, in metres
    struct PhysicsRopeHold3D {
        JPH::Vec3 position = JPH::Vec3::sZero();
        JPH::Quat rotation = JPH::Quat::sIdentity();  // of what holds, turned by the pin's own
    };

    /// Where the joint a pin names was last found among the nodes of its model
    struct PhysicsRopeJoint3D {
        uint32_t loadCount = 0;  // of the ModelRendererComponent
        uint32_t node = 0;
    };

    /// The space the `offset` of a pin is given in: that of the node it names, or of a joint of the model of that node
    struct PhysicsRopeSpace3D {
        PhysicsFrame3D frame;         // of the node, into the scene
        const Mat4* joint = nullptr;  // from the joint to the node; null for a pin that names none. The renderer of the node owns it
    };

    /// One end of a hanging rope
    struct PhysicsRopeEnd3D {
        RopePin pin;             // as the rope last took it: another one is a switch
        PhysicsRopeHold3D held;  // where the end was last held
        PhysicsRopeHold3D from;  // where it was when the pin was switched
        float seconds = 0.0f;    // of the blend from there
        float elapsed = 0.0f;
        Optional<float> asked;  // the blend SetPin() asked of the switch the next step sees
        PhysicsRopeJoint3D joint;
        JPH::Vec3 leaving = -JPH::Vec3::sAxisY();  // the way a clamped end leaves its pin, in the space of what holds it
    };

    /// The chain of one laying, in metres
    struct PhysicsRopeChain3D {
        Vector<JPH::Vec3> points;
        Vector<float> restLengths;  // of the segments between them
    };

    /// The rope a laying would give, for the debug draw of a world that is not built; kept for its storage
    struct PhysicsRopePreview3D {
        PhysicsRopeSkin3D skin;
        PhysicsRopeChain3D chain;
        Vector<Vec3> particles;  // in scene units
        float radius = 0.0f;     // as particles
        Array<bool, 2> pinned{};
    };

    struct PhysicsRopeRecord3D {
        RopeComponent* component = nullptr;
        RopeSolver3D solver;         // holds the rope while `laid`
        Vector<Vec3> particles;      // of the last step, in scene units; empty while there is no rope
        PhysicsRopeValues3D values;  // as last checked
        Array<bool, 2> pinned{};     // which ends it was laid with
        Array<PhysicsRopeEnd3D, 2> ends{};
        PhysicsRopeSkin3D skin;                                 // the joints it drives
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
     * @p joint spares the search for the joint of the pin; @p segmentBuffer is scratch: a caller that keeps both allocates nothing once the buffer
     * holds the longest name.
     */
    [[nodiscard]] std::expected<PhysicsRopeHold3D, PhysicsRopeRefusal> ResolveRopePin3D(SceneNode& root, const RopePin& pin, size_t end, float unitsPerMeter, PhysicsRopeJoint3D& joint,
                                                                                        String& segmentBuffer);

    /// The space of @p pin, whose `node` is not empty; the other parameters as of ResolveRopePin3D()
    [[nodiscard]] std::expected<PhysicsRopeSpace3D, PhysicsRopeRefusal> ResolveRopeSpace3D(SceneNode& root, const RopePin& pin, size_t end, PhysicsRopeJoint3D& joint, String& segmentBuffer);

    /// The map from the space of @p node into the scene; empty where a scale of the node or above it is not even and positive
    [[nodiscard]] Optional<PhysicsFrame3D> ComposeRopeFrame3D(const SceneNode& node);

    /// The turn of an affine @p matrix, its scale and shear taken out; none for one that has no direction left
    [[nodiscard]] JPH::Quat FindRopeTurn3D(const Mat4& matrix);

    /// Where the end of a switched pin is on its way to @p target
    [[nodiscard]] PhysicsRopeHold3D BlendRopeHold3D(const PhysicsRopeEnd3D& end, const PhysicsRopeHold3D& target);

    /// Lays what is to be laid and steps every rope of an enabled component, after the bodies of the step were written into their nodes
    void StepPhysicsRopes3D(PhysicsWorld3DState& state, Scene& scene, float deltaTime);

    /// Shapes the rope of @p component as the first step of a world of @p world would lay it, into @p preview; false where it would lay none. No record
    /// is written and nothing is logged
    [[nodiscard]] bool PreviewPhysicsRope3D(PhysicsWorld3DState& state, SceneNode& root, const RopeComponent& component, const PhysicsWorld3DValues& world, PhysicsRopePreview3D& preview);

    /// Takes the rope of @p record away; it is laid anew by a later step
    void UnlayPhysicsRope3D(PhysicsRopeRecord3D& record);

    /// The findings about what the pins and the length of @p component name; without @p scene (a node file) no path can be checked
    void CheckRopePins3D(const RopeComponent& component, Scene* scene, const PhysicsRopeValues3D& values, float unitsPerMeter, ComponentProblems& problems);

    /// For a person, why there is no rope; @p refusal is not None
    [[nodiscard]] String DescribeRopeRefusal3D(PhysicsRopeRefusal refusal);

}  // namespace BECore
