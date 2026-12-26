#pragma once

#include <BECore/Math/Vec3.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Scene/IComponent.h>
#include <BECore/Utils/PassKey.h>
#include <Physics/PhysicsVec3.h>
#include <cstdint>

namespace BECore {

    class PhysicsSimulation;
    class PhysicsWorld2D;

    namespace SceneEvents {
        struct SceneSimulationEvent;
    }  // namespace SceneEvents

    /**
     * @brief Gives its scene a 2D physics world (PhysicsWorld2D) and steps it once per fixed step, after the fixed updates, unless the physics
     * is paused (PhysicsSimulation)
     *
     * One per scene: while an earlier one is there, a second does nothing. The Box2D world is made by the first step and goes when this component
     * leaves the scene. A disabled one pauses the world. A write of `unitsPerMeter` or `subSteps` makes the next step build the world anew from the
     * components; gravity and `hitSpeedThreshold` change the world as it is.
     */
    class PhysicsWorld2DComponent : public IComponent {
        BE_CLASS(PhysicsWorld2DComponent, ICON = globe, CATEGORY = physics)
    public:
        PhysicsWorld2DComponent() = default;
        ~PhysicsWorld2DComponent() override = default;

        void OnAttached() override;
        void OnDetached() override;
        void OnPropertyWritten(StringView /*field*/) override {
            Apply();
        }
        void ReportProblems(const SceneNode& node, ComponentProblems& problems) const override;
        bool WantsInspectorWrites() const override {
            return true;
        }
        bool HasOnDraw() const override {
            return false;
        }

        /// In metres per second squared; +Y is down, as in the scene
        BE_CPP_ONLY("a script reads the field gravity") [[nodiscard]] Vec3 GetGravity() const {
            return _gravity;
        }
        BE_CPP_ONLY("a script writes the field gravity") void SetGravity(const Vec3& gravity) {
            _gravity = gravity;
            Apply();
        }

        /// How many scene units one metre of the simulation is
        BE_CPP_ONLY("a script reads the field unitsPerMeter") [[nodiscard]] float GetUnitsPerMeter() const {
            return _unitsPerMeter;
        }
        BE_CPP_ONLY("a script writes the field unitsPerMeter") void SetUnitsPerMeter(float unitsPerMeter) {
            _unitsPerMeter = unitsPerMeter;
            Apply();
        }

        /// The parts Box2D cuts one fixed step into
        BE_CPP_ONLY("a script reads the field subSteps") [[nodiscard]] int32_t GetSubSteps() const {
            return _subSteps;
        }
        BE_CPP_ONLY("a script writes the field subSteps") void SetSubSteps(int32_t subSteps) {
            _subSteps = subSteps;
            Apply();
        }

        /// In scene units per second: two shapes that close faster than this when they meet are a contact of the kind Hit
        BE_CPP_ONLY("a script reads the field hitSpeedThreshold") [[nodiscard]] float GetHitSpeedThreshold() const {
            return _hitSpeedThreshold;
        }
        BE_CPP_ONLY("a script writes the field hitSpeedThreshold") void SetHitSpeedThreshold(float speed) {
            _hitSpeedThreshold = speed;
            Apply();
        }

        /// One step outside the simulation pass; false when no world was stepped. A handler of a contact may remove this component during the call
        bool StepOnce(float deltaTime, PassKey<PhysicsSimulation>);

    private:
        void OnSimulation(const SceneEvents::SceneSimulationEvent& event);
        void Apply();

        BE_REFLECT_FIELD PhysicsVec3 _gravity{0.0f, 9.81f, 0.0f};
        BE_REFLECT_FIELD float _unitsPerMeter = 100.0f;
        BE_REFLECT_FIELD int32_t _subSteps = 4;
        BE_REFLECT_FIELD float _hitSpeedThreshold = 100.0f;
        PhysicsWorld2D* _world = nullptr;  // where this component is registered
    };

}  // namespace BECore
