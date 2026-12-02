#pragma once

#include <BECore/Types/Types.h>
#include <type_traits>

namespace BECore {

    class ObjectEventChannel;

    /// Calls one handler: `instance` is what the link was bound with, `event` the published payload.
    using ObjectEventInvoker = void (*)(void* instance, const void* event);

    /**
     * @brief One subscription to the event member of an object.
     *
     * Bound by `ObjectEventChannel::Connect`; `Reset()` and the destructor end it. If the channel dies first it unbinds the
     * link, so a later `Reset()` is a no-op. The channel keeps the link's address: a link is neither copied nor moved.
     * One thread only.
     */
    class ObjectEventLink {
    public:
        ObjectEventLink() = default;
        ~ObjectEventLink() {
            Reset();
        }

        ObjectEventLink(const ObjectEventLink&) = delete;
        ObjectEventLink& operator=(const ObjectEventLink&) = delete;
        ObjectEventLink(ObjectEventLink&&) = delete;
        ObjectEventLink& operator=(ObjectEventLink&&) = delete;

        /// Ends the subscription now; a link that is not bound, or whose channel is gone, does nothing.
        inline void Reset();

        /// True while a channel holds this link's listener.
        [[nodiscard]] bool IsBound() const {
            return _channel != nullptr;
        }

    private:
        friend class ObjectEventChannel;

        ObjectEventChannel* _channel = nullptr;
    };

    /**
     * @brief The listeners of one event member, type-erased.
     *
     * Delivery rules are those of `EventChannel` (`Events/CLAUDE.md`, "Delivery rules"): `Publish` calls the listeners from
     * the last connected to the first, over the count at its start, so a listener connected by a handler is first called by
     * the next `Publish`; a removal outside a dispatch moves the last listener into the freed slot; a removal inside one
     * leaves a tombstone, skipped if the listener has not run yet and compacted when the outermost `Publish` ends.
     *
     * It is not an `EventChannel` on purpose: that one reads its own members after the last handler returned, so it cannot
     * outlive its owner inside a handler, and it is the hot path of every event. Here the owner may die in a handler of its
     * own dispatch (a button whose click handler deletes the button): `Publish` then returns without touching the channel
     * again, also every outer `Publish` of the same channel. What the handler does after that with the dead object is its own.
     *
     * Identity of a listener is its link. One thread only. Header only: `BECoreModule` cannot link `EventsModule` and the
     * member is in types of every module.
     */
    class ObjectEventChannel {
    public:
        ObjectEventChannel() = default;
        ~ObjectEventChannel() {
            // Every dispatch on the stack must stop reading this object once its handler returns.
            for (DispatchFrame* frame = _innermost; frame != nullptr; frame = frame->outer) {
                frame->channelDied = true;
            }
            for (const Entry& entry : _entries) {
                if (entry.link != nullptr) {
                    entry.link->_channel = nullptr;
                }
            }
        }

        ObjectEventChannel(const ObjectEventChannel&) = delete;
        ObjectEventChannel& operator=(const ObjectEventChannel&) = delete;

        /// Binds @p link as the newest listener; a link that was bound (here or to another channel) is released first.
        void Connect(ObjectEventLink& link, void* instance, ObjectEventInvoker invoker) {
            link.Reset();
            _entries.push_back({&link, instance, invoker});
            link._channel = this;
        }

        /// Calls the listeners with @p event; allocates nothing.
        void Publish(const void* event) {
            DispatchFrame frame{_innermost, false};
            _innermost = &frame;
            ++_publishDepth;
            for (size_t pos = _entries.size(); pos; --pos) {
                // A copy: the handler may connect and grow the list.
                const Entry entry = _entries[pos - 1];
                if (entry.invoker == nullptr) {
                    continue;
                }
                entry.invoker(entry.instance, event);
                if (frame.channelDied) {
                    return;
                }
            }
            _innermost = frame.outer;
            if (--_publishDepth == 0 && _hasRemoved) {
                Compact();
            }
        }

        /// Listeners that will be called, not counting the removed ones a running dispatch has not compacted yet.
        [[nodiscard]] size_t ListenerCount() const {
            size_t count = 0;
            for (const Entry& entry : _entries) {
                if (entry.invoker != nullptr) {
                    ++count;
                }
            }
            return count;
        }

    private:
        friend class ObjectEventLink;

        struct Entry {
            ObjectEventLink* link = nullptr;
            void* instance = nullptr;
            ObjectEventInvoker invoker = nullptr;  // null: removed while a dispatch was running
        };

        /// A `Publish` on the stack; the destructor of the channel reaches every one of them through `_innermost`.
        struct DispatchFrame {
            DispatchFrame* outer;
            bool channelDied;
        };

        void Remove(const ObjectEventLink& link) {
            for (size_t pos = _entries.size(); pos; --pos) {
                if (_entries[pos - 1].link != &link) {
                    continue;
                }
                if (_publishDepth > 0) {
                    _entries[pos - 1].link = nullptr;
                    _entries[pos - 1].invoker = nullptr;
                    _hasRemoved = true;
                } else {
                    if (pos != _entries.size()) {
                        _entries[pos - 1] = _entries.back();
                    }
                    _entries.pop_back();
                }
                return;
            }
        }

        void Compact() {
            size_t kept = 0;
            for (const Entry& entry : _entries) {
                if (entry.invoker != nullptr) {
                    _entries[kept++] = entry;
                }
            }
            _entries.resize(kept);
            _hasRemoved = false;
        }

        Vector<Entry> _entries;
        DispatchFrame* _innermost = nullptr;
        uint32_t _publishDepth = 0;
        bool _hasRemoved = false;
    };

    inline void ObjectEventLink::Reset() {
        if (_channel != nullptr) {
            ObjectEventChannel* channel = _channel;
            _channel = nullptr;
            channel->Remove(*this);
        }
    }

    /**
     * @brief The member of a reflected class that makes an event of one object: `BE_EVENT_FIELD ObjectEvent<Payload> _clicked;`.
     *
     * `Payload` is a reflected type (`BE_EVENT` or `BE_CLASS`, `EventBase` not needed) that a handler receives. The member owns
     * its listeners: an object that dies drops them, a subscription that dies first drops its listener from the object.
     * Handlers are subscribed by name through `EventSubscriptions` (`Events/EventsByName.h`) or bound to a link directly.
     *
     * Copy and move make an **empty** channel and assignment keeps the listeners: they belong to the instance, not to the
     * value (a copied node must not call the original's listeners, and a link would otherwise point at a moved address).
     * Every event member costs one channel: about 48 bytes.
     */
    template <typename TPayload>
    class ObjectEvent {
    public:
        using Payload = TPayload;

        ObjectEvent() = default;
        ObjectEvent(const ObjectEvent&) {}
        ObjectEvent(ObjectEvent&&) noexcept {}
        ObjectEvent& operator=(const ObjectEvent&) {
            return *this;
        }
        ObjectEvent& operator=(ObjectEvent&&) noexcept {
            return *this;
        }

        /// Calls the listeners with @p payload; the object may be destroyed by a handler, so touch nothing of it afterwards.
        void Emit(const Payload& payload) {
            _channel.Publish(&payload);
        }

        [[nodiscard]] ObjectEventChannel& Channel() {
            return _channel;
        }

        [[nodiscard]] const ObjectEventChannel& Channel() const {
            return _channel;
        }

    private:
        ObjectEventChannel _channel;
    };

    template <typename T>
    struct IsObjectEvent : std::false_type {};

    template <typename TPayload>
    struct IsObjectEvent<ObjectEvent<TPayload>> : std::true_type {};

}  // namespace BECore
