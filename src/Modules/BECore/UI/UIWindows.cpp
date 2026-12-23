#include "UIWindows.h"

#include <EASTL/algorithm.h>
#include <Events/UIWindowEvents.h>

namespace BECore {

    void UIWindows::Open(PoolString window) {
        if (window.Empty()) {
            return;
        }
        if (!Find(window)) {
            Push(window, {}, false);
        } else if (Raise(window)) {
            ++_version;
        }
        Deliver();
    }

    bool UIWindows::Close(PoolString window) {
        const auto found = eastl::find_if(_stack.begin(), _stack.end(), [window](const UIOpenWindow& open) { return open.window == window; });
        if (found == _stack.end()) {
            return false;
        }
        _stack.erase(found);
        _notes.push_back({window, {}, false});
        ++_version;
        OpenNextQueued();
        Deliver();
        return true;
    }

    bool UIWindows::CloseTop() {
        return !_stack.empty() && Close(_stack.back().window);
    }

    void UIWindows::Enqueue(PoolString window, PoolString value) {
        if (window.Empty()) {
            return;
        }
        _queue.push_back({window, value});
        ++_version;
        OpenNextQueued();
        Deliver();
    }

    void UIWindows::Clear() {
        _notes.erase(_notes.begin() + static_cast<ptrdiff_t>(_delivered), _notes.end());
        if (_stack.empty() && _queue.empty()) {
            return;
        }
        _stack.clear();
        _queue.clear();
        ++_version;
    }

    void UIWindows::Restore(Span<const UIOpenWindow> stack, Span<const UIQueuedWindow> queue) {
        Clear();
        for (const UIOpenWindow& open : stack) {
            _stack.push_back({open.window, ++_serial, open.fromQueue});
        }
        _queue.assign(queue.begin(), queue.end());
        ++_version;
    }

    const UIOpenWindow* UIWindows::Find(PoolString window) const {
        const auto found = eastl::find_if(_stack.begin(), _stack.end(), [window](const UIOpenWindow& open) { return open.window == window; });
        return found != _stack.end() ? &*found : nullptr;
    }

    bool UIWindows::Raise(PoolString window) {
        const auto found = eastl::find_if(_stack.begin(), _stack.end(), [window](const UIOpenWindow& open) { return open.window == window; });
        if (found == _stack.end() || found + 1 == _stack.end()) {
            return false;
        }
        eastl::rotate(found, found + 1, _stack.end());
        return true;
    }

    void UIWindows::Push(PoolString window, PoolString value, bool fromQueue) {
        _stack.push_back({window, ++_serial, fromQueue});
        _notes.push_back({window, value, true});
        ++_version;
    }

    void UIWindows::OpenNextQueued() {
        if (_queue.empty() || eastl::any_of(_stack.begin(), _stack.end(), [](const UIOpenWindow& open) { return open.fromQueue; })) {
            return;
        }
        const UIQueuedWindow next = _queue.front();
        _queue.erase(_queue.begin());
        ++_version;
        if (!Find(next.window)) {
            Push(next.window, next.value, true);
            return;
        }
        Raise(next.window);
        _stack.back().fromQueue = true;
        _notes.push_back({next.window, next.value, true});
    }

    void UIWindows::Deliver() {
        if (_delivering) {
            return;
        }
        _delivering = true;
        while (_delivered < _notes.size()) {
            const Note note = _notes[_delivered++];  // a copy: a handler adds notes
            if (note.opened) {
                UIWindowEvents::UIWindowOpenedEvent::Emit(note.window, note.value);
            } else {
                UIWindowEvents::UIWindowClosedEvent::Emit(note.window);
            }
        }
        _notes.clear();
        _delivered = 0;
        _delivering = false;
    }

}  // namespace BECore
