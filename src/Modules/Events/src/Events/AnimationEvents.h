#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <Events/EventBase.h>

namespace BECore {
    class SceneNode;
}  // namespace BECore

namespace BECore::AnimationEvents {

    /// An AnimatorComponent played past a moment its `events` name. Subscribed to by name, never made by name: it has no default constructor
    struct AnimationClipEvent : public EventBase<AnimationClipEvent> {
        BE_EVENT(AnimationClipEvent)
        BE_REFLECT_FIELD PoolString event;
        BE_REFLECT_FIELD PoolString clip;
        BE_REFLECT_FIELD PoolString layer;  ///< the name of the animator's layer; empty is the base
        SceneNode* node = nullptr;          ///< the animator's, alive while the event is delivered

        AnimationClipEvent(SceneNode& n, PoolString e, PoolString c, PoolString l) : event(e), clip(c), layer(l), node(&n) {}
    };

}  // namespace BECore::AnimationEvents
