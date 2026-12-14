#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Types/Types.h>
#include <Events/EventBase.h>
#include <cstdint>

namespace BECore {
    class SceneNode;
}  // namespace BECore

namespace BECore::SkeletonEvents {

    /**
     * A SkeletonComponent played past an event of a clip. Subscribed to by name, never made by name: it has no default constructor.
     *
     * Not named after the `SkeletonClipEvent` of the file format: the type registry finds a type by its simple class name, so two
     * of one name would refuse the second.
     */
    struct SkeletonClipEventFired : public EventBase<SkeletonClipEventFired> {
        BE_EVENT(SkeletonClipEventFired)
        BE_REFLECT_FIELD PoolString event;
        BE_REFLECT_FIELD PoolString clip;
        BE_REFLECT_FIELD PoolString track;  ///< the name of the component's layer; empty is the base
        BE_REFLECT_FIELD int32_t intValue = 0;
        BE_REFLECT_FIELD float floatValue = 0.0f;
        BE_REFLECT_FIELD String stringValue;
        SceneNode* node = nullptr;  ///< the component's, alive while the event is delivered

        SkeletonClipEventFired(SceneNode& n, PoolString e, PoolString c, PoolString t, int32_t i, float f, String s)
            : event(e), clip(c), track(t), intValue(i), floatValue(f), stringValue(eastl::move(s)), node(&n) {}
    };

}  // namespace BECore::SkeletonEvents
