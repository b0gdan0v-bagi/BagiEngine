#pragma once

#include <BECore/Physics/PhysicsSceneTestSupport.h>
#include <Physics/Jolt/PhysicsWorld3DState.h>
#include <Physics/PhysicsWorld3D.h>

namespace BECore::Tests {

    inline constexpr StringView kWorld3D = R"(<node name="World3D"><components><component type="PhysicsWorld3DComponent"/></components></node>)";

    /// The scene fixture of 2D with the 3D system of the main scene: gravity is -Y, and a scene unit is a metre
    class PhysicsScene3DTest : public PhysicsSceneTest {
    protected:
        PhysicsWorld3D& Physics3D() const {
            return Main().GetOrMakeSystem<PhysicsWorld3D>();
        }

        /// The Jolt system of the built world; requires one
        JPH::PhysicsSystem& JoltSystem() const {
            return const_cast<PhysicsWorld3DState&>(Physics3D().GetState()).world.GetSystem();
        }
    };

}  // namespace BECore::Tests
