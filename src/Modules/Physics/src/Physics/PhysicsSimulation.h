#pragma once

#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Utils/EnumUtils.h>
#include <BECore/Utils/Singleton.h>
#include <cstdint>
#include <expected>

namespace BECore {

    /// The physics of the active scene as it is now, of its 2D or its 3D world (`Physics/CLAUDE.md`, "Pause, step and statistics")
    struct PhysicsSimulationReport {
        BE_CLASS(PhysicsSimulationReport)

        // In key order, so that an answer written as declared has sorted keys
        BE_REFLECT_FIELD int32_t awakeBodies = 0;
        BE_REFLECT_FIELD int32_t bodies = 0;
        BE_REFLECT_FIELD bool built = false;    // there is a Box2D or a Jolt world; without one the numbers are 0
        BE_REFLECT_FIELD int32_t contacts = 0;  // 2D: the pairs Box2D tracks, touching or only close. 3D: the pairs of solid shapes in touch, sensors not counted
        BE_REFLECT_FIELD bool paused = false;   // the switch, with or without a world
        BE_REFLECT_FIELD float stepMs = 0.0f;   // what the last step took (3D: the Jolt update alone)
        BE_REFLECT_FIELD uint64_t steps = 0;    // GetStepCount() of the world
    };

    /// Why the physics is not stepped by hand, in the order the reasons are looked at
    CORE_ENUM(PhysicsStepRefusal, uint8_t, NotPlaying, NotPaused, NoWorld)

    /**
     * @brief The pause of the physics apart from the game, and the single step under it
     *
     * One switch for the process: the same for every scene and across a Play and a Stop, not saved. Main thread only.
     */
    class PhysicsSimulation : public Singleton<PhysicsSimulation> {
    public:
        /// While true no simulation pass steps a physics world
        [[nodiscard]] bool IsPaused() const {
            return _paused;
        }
        void SetPaused(bool paused) {
            _paused = paused;
        }

        /// Whether StepOnce() may be asked for now. It does not try to build a world, so StepOnce() can still answer NoWorld
        [[nodiscard]] std::expected<void, PhysicsStepRefusal> CheckStep() const;

        /**
         * @brief Steps the 2D or the 3D world of the active scene by one fixed step, as a simulation pass does, contacts delivered
         *
         * The game does not advance with it. The handlers of the contacts run inside, so it is called where a scene may change.
         */
        std::expected<void, PhysicsStepRefusal> StepOnce();

        /// Builds nothing and allocates nothing
        [[nodiscard]] PhysicsSimulationReport MakeReport() const;

    private:
        friend class Singleton<PhysicsSimulation>;

        PhysicsSimulation() = default;

        bool _paused = false;
    };

}  // namespace BECore
