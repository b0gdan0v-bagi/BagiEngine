#pragma once

#include <BECore/Control/ControlClock.h>
#include <BECore/Math/Vec3.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Types/Types.h>
#include <cstdint>

namespace BECore {

    class ControlService;

    /// What `walk_to` answers; lengths are in scene units, the clock is that of `step`
    struct PhysicsWalkToAnswer : ControlClock {
        BE_CLASS(PhysicsWalkToAnswer)

        BE_REFLECT_FIELD bool arrived = false;
        BE_REFLECT_FIELD Optional<float> distance;  // horizontally, from the walker to where the target was last; absent once the walker is gone
        BE_REFLECT_FIELD uint32_t frames = 0;
        BE_REFLECT_FIELD Optional<Vec3> position;  // of the walker's node; absent once the walker is gone
        BE_REFLECT_FIELD Optional<PoolString> reason;
        BE_REFLECT_FIELD double seconds = 0.0;  // of game time
    };

    /**
     * @brief Registers the control method `walk_to`, which walks a character during a Play and answers when the walk is over
     *
     * `walk_to {node, target?, to?, speed?, reach?, timeout?}`: `node` is the walker and `target` the node it walks to, each a path or an id of the
     * active scene; `to` is a point `{x, y, z}`; exactly one of `target` and `to`. It runs frames as `run_until` does until the character arrives
     * (CharacterControllerComponent::WalkTo()). A target node that moved farther than the reach of the walk is walked to anew, not more often than
     * twice a second. `timeout` is game seconds, 30 by default and 60 at most.
     *
     * Answers `{arrived: true, frames, seconds, distance, position}` and the clock; `arrived: false` with `reason: "interrupted"` when the game took
     * over (the walker or the target removed, another scene active, the walk stopped or replaced by a script). Errors: `invalid_params`,
     * `no_active_app`, `no_scene`, `node_not_found`, `not_walker`, `no_path`, `walk_stuck`, `walk_timeout`; none of them leaves the walk going.
     */
    void RegisterPhysicsWalkControl(ControlService& service);

}  // namespace BECore
