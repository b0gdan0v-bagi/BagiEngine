#pragma once

#include <BECore/RefCounted/RefCounted.h>

namespace BECore {

    class IEventsProvider : public RefCounted {
    public:
        IEventsProvider() = default;
        ~IEventsProvider() override = default;

        // Turns what the outside source has queued into engine events (e.g. QuitEvent::Emit()).
        virtual void ProcessEvents() = 0;

        // The creator calls it once before EventsProviderManager::RegisterProvider, which does not call it; false means the provider is not usable.
        virtual bool Initialize() = 0;

        // Releases the outside source. The creator calls it: EventsProviderManager never does.
        virtual void Destroy() = 0;
    };

}  // namespace BECore
