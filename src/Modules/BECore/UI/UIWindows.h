#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/Types/Types.h>
#include <cstdint>

namespace BECore {

    /// A window of the stack
    struct UIOpenWindow {
        PoolString window;
        uint32_t serial = 0;     ///< new each time the window goes from closed to open, a raise keeps it: what tells a reopen from a window that stayed
        bool fromQueue = false;  ///< the queue brought it: the next entry waits until it is closed
    };

    /// A pop-up that waits for its turn
    struct UIQueuedWindow {
        PoolString window;
        PoolString value;  ///< handed to `UIWindowOpenedEvent`
    };

    /**
     * @brief The windows of the app: a stack of the open ones (the last is on top) and a queue of pop-ups. `CoreManager::GetUIWindows()`. Main thread only
     *
     * A model with no scene and no element: a window is an id, and a `UIWindowLayer` shows the child named like it. It is global, so a scene switch keeps it and an app calls Clear() when it
     * leaves a screen. The queue opens its next entry when no window that it opened is open any more, on top of whatever is, at once when none is.
     *
     * **Events** (`UIWindowOpenedEvent`, `UIWindowClosedEvent`) are delivered after the model holds the change, in the order of the changes. A handler may call back into the model: what that
     * changes is in the model at once, its events follow when the handler has returned.
     */
    class UIWindows {
    public:
        /// Opens @p window on top; an open one is raised to the top, with no event. Nothing for an empty id
        void Open(PoolString window);

        /// @return false when it was not open
        bool Close(PoolString window);

        /// Closes the window on top. @return false when none is open
        bool CloseTop();

        /// Puts a pop-up at the end of the queue; the same id may wait any number of times. Nothing for an empty id
        void Enqueue(PoolString window, PoolString value = {});

        /// Closes every window and empties the queue, with no events, and drops those not delivered yet: a reset that no handler answers by opening again
        void Clear();

        /**
         * @brief Clear(), then the windows are as @p stack (the top one last) and @p queue say, with no events: for a state that was kept
         *
         * Every window of @p stack counts as opened anew, its serial is not taken. @p stack has each window once and no empty id, @p queue no empty id.
         */
        void Restore(Span<const UIOpenWindow> stack, Span<const UIQueuedWindow> queue);

        /// The open windows, the top one last
        [[nodiscard]] Span<const UIOpenWindow> GetStack() const {
            return {_stack.data(), _stack.size()};
        }

        /// The pop-ups that wait, the next one first
        [[nodiscard]] Span<const UIQueuedWindow> GetQueue() const {
            return {_queue.data(), _queue.size()};
        }

        /// The window on top, empty when none is open
        [[nodiscard]] PoolString GetTop() const {
            return _stack.empty() ? PoolString{} : _stack.back().window;
        }

        /// The open window @p window, null when it is closed; valid until the next change
        [[nodiscard]] const UIOpenWindow* Find(PoolString window) const;

        /// Grows on every change of the stack or the queue; never goes back, not even after Clear()
        [[nodiscard]] uint64_t GetVersion() const {
            return _version;
        }

    private:
        /// An event that is not delivered yet
        struct Note {
            PoolString window;
            PoolString value;
            bool opened = false;
        };

        /// Moves an open window to the top. @return false when it is there already or is not open
        bool Raise(PoolString window);
        void Push(PoolString window, PoolString value, bool fromQueue);
        /// Brings the next entry of the queue when no window that the queue opened is open
        void OpenNextQueued();
        /// Emits the notes in order; a call from inside a handler leaves its notes to the call that is emitting
        void Deliver();

        Vector<UIOpenWindow> _stack;
        Vector<UIQueuedWindow> _queue;
        Vector<Note> _notes;
        size_t _delivered = 0;  ///< how many of `_notes` were emitted
        bool _delivering = false;
        uint32_t _serial = 0;
        uint64_t _version = 0;
    };

}  // namespace BECore
