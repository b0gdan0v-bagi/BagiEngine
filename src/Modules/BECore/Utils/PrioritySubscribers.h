#pragma once

#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Types/Types.h>
#include <EASTL/sort.h>

namespace BECore {

    /**
     * @brief Sorts @p subscribers by GetPriority() and connects them again, so that an event reaches the lowest number first.
     *
     * Equal priorities keep their order in the list. `TSubscriber` has `GetPriority()`, `Disconnect()` and an `Initialize()` that connects on every call.
     */
    template <typename TSubscriber>
    void ConnectByPriority(Vector<IntrusivePtr<TSubscriber>>& subscribers) {
        // Insertion sort is stable and allocates nothing
        eastl::insertion_sort(subscribers.begin(), subscribers.end(), [](const auto& a, const auto& b) { return a->GetPriority() < b->GetPriority(); });

        // Publish calls the last connected listener first, and a disconnect moves the last entry into the freed slot, so the order the deserializer left
        // depends on the config. Hence every one is disconnected before the first is connected again, from the highest priority number to the lowest.
        for (const auto& subscriber : subscribers) {
            subscriber->Disconnect();
        }
        for (size_t pos = subscribers.size(); pos > 0; --pos) {
            subscribers[pos - 1]->Initialize();
        }
    }

    /// The first element that is a `TTarget`, or null
    template <typename TTarget, typename TBase>
    TTarget* FindByType(const Vector<IntrusivePtr<TBase>>& items) {
        for (const auto& item : items) {
            if (auto* typed = dynamic_cast<TTarget*>(item.Get())) {
                return typed;
            }
        }
        return nullptr;
    }

}  // namespace BECore
