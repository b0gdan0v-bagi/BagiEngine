#pragma once

#include <BECore/Scene/SceneSystem.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/PassKey.h>
#include <cstdint>

namespace BECore {

    class PhysicsWorld3DComponent;
    class Scene;
    struct PhysicsWorld3DState;

    /**
     * @brief The 3D physics of one scene: from the first step until the world component leaves, the Jolt world made of its components
     * (`Physics/Jolt/CLAUDE.md`)
     *
     * It steps for the first PhysicsWorld3DComponent of the scene; without one nothing is simulated, and a scene that has a PhysicsWorld2DComponent is
     * simulated in 2D only.
     */
    class PhysicsWorld3D final : public SceneSystem {
    public:
        explicit PhysicsWorld3D(Scene& scene);
        ~PhysicsWorld3D() override;

        /// True while there is a Jolt world
        [[nodiscard]] bool IsBuilt() const;

        /// How many steps were simulated; it never goes back
        [[nodiscard]] uint64_t GetStepCount() const;

        /// The threads each world built from now on asks for in place of the setting `physicsThreads`; 0 gives the setting back
        void SetThreadCount(uint32_t threads);
        /// The threads the built world steps with, which may be fewer than were asked for; 0 while there is no world
        [[nodiscard]] uint32_t GetThreadCount() const;

        /// For the module and its tests: the type is in Physics/Jolt/
        [[nodiscard]] const PhysicsWorld3DState& GetState() const;

        void AddWorld(PhysicsWorld3DComponent& component, PassKey<PhysicsWorld3DComponent>);
        void RemoveWorld(PhysicsWorld3DComponent& component, PassKey<PhysicsWorld3DComponent>);
        /// After a field of @p component was written: the world is dropped when a value that is built into it changed, else it takes the rest as it is
        void ApplySettings(const PhysicsWorld3DComponent& component, PassKey<PhysicsWorld3DComponent>);
        /// False when nothing was stepped: @p component is not the running one, or the scene is simulated in 2D
        bool Step(const PhysicsWorld3DComponent& component, float deltaTime, PassKey<PhysicsWorld3DComponent>);

    private:
        /// Makes the Jolt world with the settings of @p settings
        void Build(const PhysicsWorld3DComponent& settings);
        /// Destroys the Jolt world; the components stay registered
        void Drop();
        /// True when the scene has a 2D world component, which wins; logs that once while it is so
        bool IsRunIn2D();

        Scene& _scene;
        UniquePtr<PhysicsWorld3DState> _state;
    };

}  // namespace BECore
