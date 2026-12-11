#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <Events/EventBase.h>

namespace BECore::AnimationEvents {

    /**
     * @brief An `AnimationClip` played past one of its `events` (`Clips/CLAUDE.md`, "Events")
     *
     * Sent at once (`Emit`) from inside the tween that plays the clip, so a handler may stop that clip. Not `AnimationClipEvent`, which is the
     * `AnimatorComponent`'s (a model's clip) and carries a node pointer: a clip event tells its node by name, because a node has no id and
     * a pointer could outlive it.
     */
    struct ClipEvent : public EventBase<ClipEvent> {
        BE_EVENT(ClipEvent)
        BE_REFLECT_FIELD PoolString name;  ///< the event's own name
        BE_REFLECT_FIELD float value = 0.0f;
        /// The config name of the clip the event is in (a nested clip's own name); `<embedded>` for an AnimationPlayerComponent's own clip;
        /// empty when the player was given no name
        BE_REFLECT_FIELD PoolString clip;
        BE_REFLECT_FIELD PoolString node;  ///< the name of the node the clip plays on

        ClipEvent() = default;
        ClipEvent(PoolString eventName, float eventValue, PoolString clipName, PoolString nodeName) : name(eventName), value(eventValue), clip(clipName), node(nodeName) {}
    };

}  // namespace BECore::AnimationEvents
