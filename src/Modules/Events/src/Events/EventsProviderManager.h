#pragma once

#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Types/Types.h>
#include <Events/IEventsProvider.h>

namespace BECore {

    class EventsProviderManager {
    public:
        EventsProviderManager() = default;
        ~EventsProviderManager() = default;

        void RegisterProvider(const IntrusivePtr<IEventsProvider>& provider);
        [[deprecated("unused by the engine, removed in the next major release")]] void UnregisterProvider(const IntrusivePtr<IEventsProvider>& provider);

        void ProcessEvents() const;

    private:
        Vector<IntrusivePtr<IEventsProvider>> _providers;
    };

}  // namespace BECore
