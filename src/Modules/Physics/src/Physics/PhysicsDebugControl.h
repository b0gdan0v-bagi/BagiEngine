#pragma once

namespace BECore {

    class ControlService;

    /**
     * @brief Registers the control method of the physics debug draw (`PhysicsDebugDraw.h`)
     *
     * `physics_debug_draw {enabled?, shapes?, bounds?, contacts?, joints?}` sets the options that are given and answers all of them,
     * `{bounds, contacts, enabled, joints, shapes}`; without params it only reads. A given option that is not a boolean is
     * `invalid_params` and changes nothing.
     */
    void RegisterPhysicsDebugControl(ControlService& service);

}  // namespace BECore
