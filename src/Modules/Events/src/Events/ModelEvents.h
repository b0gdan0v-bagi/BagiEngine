#pragma once

#include <BECore/PoolString/PoolString.h>
#include <Events/EventBase.h>

namespace BECore {
    namespace ModelEvents {

        /// The cache holds a new model at @c path, made from the changed file: who holds the old one loads the path again
        struct ModelReloadedEvent : public EventBase<ModelReloadedEvent> {
            PoolString path;

            explicit ModelReloadedEvent(PoolString reloaded) : path(reloaded) {}
        };

    }  // namespace ModelEvents
}  // namespace BECore
