#pragma once

#include <BECore/Types/Containers.h>
#include <BECore/Types/Types.h>
#include <Events/EventChannel.h>
#include <cstddef>
#include <utility>

namespace BECore {

    /**
     * @brief RAII holder for event subscriptions using EventConnection
     *
     * The subscriptions end when the holder is destroyed. Inherit from it to subscribe (usage: Events/CLAUDE.md).
     */
    class SubscriptionHolder {
    public:
        SubscriptionHolder() = default;

        virtual ~SubscriptionHolder() {
            UnsubscribeAll();
        }

        // Not movable: a connection is bound to the address that subscribed, so a moved holder would keep calling the object it left, after
        // that object died too
        SubscriptionHolder(const SubscriptionHolder&) = delete;
        SubscriptionHolder& operator=(const SubscriptionHolder&) = delete;
        SubscriptionHolder(SubscriptionHolder&&) = delete;
        SubscriptionHolder& operator=(SubscriptionHolder&&) = delete;

    protected:
        /// Subscribes `instance` and keeps the connection until the destructor or UnsubscribeAll().
        template <typename Event, auto Handler, typename T>
        void Subscribe(T* instance) {
            Keep(Event::template Subscribe<Handler>(instance, {}));
        }

        /// Drops every held connection now; the destructor does the same.
        void UnsubscribeAll() {
            // In the order of the subscriptions: what a disconnect does to the order of the other listeners depends on it
            for (Links* links = std::exchange(_links, nullptr); links != nullptr;) {
                Links* const next = links->next;
                delete links;
                links = next;
            }
        }

    private:
        static constexpr size_t kConnectionsPerBlock = 2;

        /**
         * Connections apart from the object, in pooled blocks: a holder that subscribes to nothing, as nearly every component of a big scene, is a
         * pointer larger and no more, and one that does reaches no heap. A pass over very many components is as fast as they are small.
         */
        struct Links {
            // The pool is in BECore/Memory/SubscriptionLinks.cpp: the asserts of its headers subscribe through this one
            static void* operator new(size_t size);
            static void operator delete(void* block);

            ~Links() {
                for (EventConnection& connection : connections) {
                    connection.Reset();
                }
            }

            Array<EventConnection, kConnectionsPerBlock> connections;
            size_t count = 0;
            Links* next = nullptr;
        };

        void Keep(EventConnection connection) {
            Links** last = &_links;
            while (*last != nullptr && ((*last)->count == kConnectionsPerBlock)) {
                last = &(*last)->next;
            }
            if (*last == nullptr) {
                *last = new Links();
            }
            (*last)->connections[(*last)->count++] = std::move(connection);
        }

        Links* _links = nullptr;
    };

}  // namespace BECore
