#pragma once

#include <BECore/Math/Vec3.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Scene/IComponent.h>
#include <BECore/Types/Types.h>
#include <Physics/PhysicsVec3.h>
#include <cstdint>

namespace BECore {

    class PhysicsJointBuilder;
    class PhysicsWorld2D;
    class PhysicsWorld3D;

    /**
     * @brief The base of a joint of the physics world between the bodies of two nodes of its scene; the node of the component takes no part in it
     *
     * `bodyA` and `bodyB` are node paths from the scene root (`Scene/SceneNodePath.h`) to the nodes that hold the RigidBodyComponent. `anchorA` and
     * `anchorB` are points of those two nodes, each measured from the centre of its box (in 3D from the node's position) in the space of the node
     * and scaled as the `offset` of a collider; the joint brings the two together, but a distance joint holds them apart. The two bodies collide with each other only with
     * `collideConnected`.
     */
    class JointComponent : public IComponent {
        BE_CLASS(JointComponent, CATEGORY = physics)
    public:
        JointComponent() = default;
        ~JointComponent() override = default;

        void OnAttached() override;
        void OnDetached() override;
        void OnPropertyWritten(StringView field) override;
        void ReportProblems(const SceneNode& node, ComponentProblems& problems) const override;
        bool WantsInspectorWrites() const override {
            return true;
        }
        bool HasOnDraw() const override {
            return false;
        }

        BE_CPP_ONLY("a script reads the field bodyA") [[nodiscard]] const String& GetBodyA() const {
            return _bodyA;
        }
        BE_CPP_ONLY("a script reads the field bodyB") [[nodiscard]] const String& GetBodyB() const {
            return _bodyB;
        }
        BE_CPP_ONLY("a script writes the fields bodyA and bodyB") void SetBodies(StringView bodyA, StringView bodyB);

        BE_CPP_ONLY("a script reads the field anchorA") [[nodiscard]] Vec3 GetAnchorA() const {
            return _anchorA;
        }
        BE_CPP_ONLY("a script reads the field anchorB") [[nodiscard]] Vec3 GetAnchorB() const {
            return _anchorB;
        }
        BE_CPP_ONLY("a script writes the fields anchorA and anchorB") void SetAnchors(const Vec3& anchorA, const Vec3& anchorB);

        BE_CPP_ONLY("a script reads the field collideConnected") [[nodiscard]] bool CollidesConnected() const {
            return _collideConnected;
        }

        /// Gives @p builder the kind of the joint and its numbers
        BE_CPP_ONLY("engine: the physics worlds make the joint") virtual void BuildJoint(PhysicsJointBuilder& builder) const = 0;

    private:
        template <typename Record, bool kIn3D>
        friend class PhysicsRecords;

        BE_REFLECT_FIELD String _bodyA;
        BE_REFLECT_FIELD String _bodyB;
        BE_REFLECT_FIELD PhysicsVec3 _anchorA;
        BE_REFLECT_FIELD PhysicsVec3 _anchorB;
        BE_REFLECT_FIELD bool _collideConnected = false;
        PhysicsWorld2D* _world = nullptr;  // where this component is registered
        PhysicsWorld3D* _world3D = nullptr;
        uint32_t _physicsRecord = 0;    // its record in _world
        uint32_t _physicsRecord3D = 0;  // and in _world3D
    };

}  // namespace BECore
