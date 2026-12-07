#pragma once

namespace BECore {

    class ControlService;

    /**
     * @brief Registers the control methods of the physics pause and single step (`PhysicsSimulation.h`)
     *
     * `physics_pause {paused?}` sets the pause when it is given; a `paused` that is not a boolean is `invalid_params` and changes nothing.
     * `physics_step {}` steps once inside the call, so it needs no frame of the game; it fails with `not_playing`, `not_paused` or `no_world`.
     * Both answer the report of the world, after what they did: `{awakeBodies, bodies, built, contacts, paused, stepMs, steps}`.
     */
    void RegisterPhysicsSimulationControl(ControlService& service);

}  // namespace BECore
