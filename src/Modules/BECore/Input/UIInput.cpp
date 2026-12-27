#include "UIInput.h"

#include <BECore/Edit/PlaySession.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Input/InputMap.h>
#include <BECore/Input/InputObserver.h>
#include <BECore/Time/FrameDemand.h>
#include <EASTL/algorithm.h>
#include <Events/SDLEvents.h>
#include <chrono>

namespace BECore {

    namespace {

        /// Every pointer comes through a Dispatch*, a real one and an injected one: the idle time of the decorative loops starts again
        void NotePointerInput() {
            CoreManager::GetFrameDemand().NoteInput(std::chrono::steady_clock::now());
        }

    }  // namespace

    void UIInput::Register(IUIInputHandler& handler, int order) {
        ASSERT(!IsRegistered(handler), "UIInput: the handler is registered twice");
        if (IsRegistered(handler)) {
            return;
        }

        const Entry entry{&handler, order};
        if (_dispatchDepth > 0) {
            _registeredDuringDispatch.push_back(entry);
        } else {
            Insert(entry);
        }
    }

    void UIInput::Unregister(IUIInputHandler& handler) {
        // At once, even inside a dispatch: the tracker only compares pointers, and a handler that is going away must not be
        // given a leave or an up afterwards
        _tracker.Forget(handler);

        auto pending = eastl::find_if(_registeredDuringDispatch.begin(), _registeredDuringDispatch.end(), [&](const Entry& entry) { return entry.handler == &handler; });
        if (pending != _registeredDuringDispatch.end()) {
            _registeredDuringDispatch.erase(pending);
        }

        auto it = eastl::find_if(_entries.begin(), _entries.end(), [&](const Entry& entry) { return entry.handler == &handler; });
        if (it == _entries.end()) {
            return;
        }
        if (_dispatchDepth > 0) {
            it->handler = nullptr;  // the dispatch walks _entries by index, so it must not shift
        } else {
            _entries.erase(it);
        }
    }

    bool UIInput::IsRegistered(const IUIInputHandler& handler) const {
        const auto isHandler = [&](const Entry& entry) { return entry.handler == &handler; };
        return eastl::any_of(_entries.begin(), _entries.end(), isHandler) || eastl::any_of(_registeredDuringDispatch.begin(), _registeredDuringDispatch.end(), isHandler);
    }

    bool UIInput::HoldsPress(const IUIInputHandler& handler, uint32_t which) const {
        return _tracker.HoldsPress(handler, which);
    }

    bool UIInput::IsDeliveringCapture(const IUIInputHandler& handler) const {
        return _deliveringHolder == &handler;
    }

    bool UIInput::IsLive(const IUIInputHandler& handler) const {
        return eastl::any_of(_entries.begin(), _entries.end(), [&](const Entry& entry) { return entry.handler == &handler; });
    }

    template <typename SDLEventType>
    UIInput::Consumption UIInput::Walk(const SDLEventType& event, float x, float y, bool (IUIInputHandler::*handle)(const SDLEventType&), const IUIInputHandler* skip) {
        for (size_t i = 0; i < _entries.size(); ++i) {
            IUIInputHandler* handler = _entries[i].handler;
            if (handler == nullptr || handler == skip || !handler->ContainsPoint(x, y)) {
                continue;
            }
            if ((handler->*handle)(event)) {
                // It may have unregistered itself while answering; its entry is then empty and it must not be remembered
                return Consumption{true, _entries[i].handler == handler ? handler : nullptr, handler};
            }
        }
        return Consumption{};
    }

    void UIInput::BeginDispatch() {
        ++_dispatchDepth;
        ++_dispatchSerial;
    }

    void UIInput::EndDispatch() {
        --_dispatchDepth;
        ++_dispatchSerial;
        if (_dispatchDepth == 0) {
            ApplyDeferredChanges();
        }
    }

    bool UIInput::DispatchMouseButtonDown(const SDL_MouseButtonEvent& event) {
        NotePointerInput();
        if (_observer != nullptr) {
            _observer->OnPointerPressing(event);
        }
        BeginDispatch();
        const uint32_t textClaims = _textInput.BeginPress({});
        const Consumption result = Walk(event, event.x, event.y, &IUIInputHandler::OnMouseButtonDown, nullptr);
        _lastPressTaker = result.taker;
        if (result.handler != nullptr) {
            _tracker.BeginCapture(event.which, event.button, *result.handler);
        }
        // After the capture: what the loss of the focus destroys then takes its capture with it
        if (event.button == SDL_BUTTON_LEFT) {
            _textInput.EndPress({}, textClaims);
        }
        EndDispatch();
        if (_observer != nullptr) {
            _observer->OnPointerPressed(event, result.taker);
        }

        if (!result.consumed) {
            if (!CoreManager::GetPlaySession().IsEditing()) {
                CoreManager::GetInputMap().SetMouseButton(event.button, event.which, true);
            }
            SDLEvents::MouseButtonDownEvent::Emit(event);
        }
        return result.consumed;
    }

    bool UIInput::DispatchMouseButtonUp(const SDL_MouseButtonEvent& event) {
        NotePointerInput();
        if (_observer != nullptr) {
            _observer->OnPointerReleasing(event);
        }
        BeginDispatch();
        bool consumed = false;
        // A dispatch nested in a handler's up has its own answer to IsDeliveringCapture, so the outer holder is put back after
        const IUIInputHandler* const outerHolder = _deliveringHolder;
        if (IUIInputHandler* holder = _tracker.FindCapture(event.which, event.button); holder != nullptr) {
            // Ended first: the holder's answer does not matter and it may unregister or dispatch again inside the call
            _tracker.EndCapture(event.which, event.button);
            _deliveringHolder = holder;
            holder->OnMouseButtonUp(event);
            consumed = true;
        } else {
            _deliveringHolder = nullptr;
            consumed = Walk(event, event.x, event.y, &IUIInputHandler::OnMouseButtonUp, nullptr).consumed;
        }
        _deliveringHolder = outerHolder;
        EndDispatch();

        // Whoever took the release: a press the map never heard of releases nothing
        CoreManager::GetInputMap().SetMouseButton(event.button, event.which, false);
        if (!consumed) {
            SDLEvents::MouseButtonUpEvent::Emit(event);
        }
        return consumed;
    }

    void UIInput::CancelPress(uint32_t which, uint8_t button) {
        if (_tracker.FindCapture(which, button) == nullptr) {
            return;
        }
        SDL_MouseButtonEvent up{};
        up.type = SDL_EVENT_MOUSE_BUTTON_UP;
        up.which = which;
        up.button = button;
        up.x = kOffTheOutput;
        up.y = kOffTheOutput;
        DispatchMouseButtonUp(up);
    }

    bool UIInput::DispatchMouseMotion(const SDL_MouseMotionEvent& event) {
        NotePointerInput();
        if (_observer != nullptr) {
            _observer->OnPointerMoving(event);
        }
        BeginDispatch();

        Consumption result;
        IUIInputHandler* holder = _tracker.FindCaptureOfPointer(event.which);
        if (holder != nullptr && holder->OnMouseMotion(event)) {
            result = Consumption{true, IsLive(*holder) ? holder : nullptr};
        } else {
            result = Walk(event, event.x, event.y, &IUIInputHandler::OnMouseMotion, holder);
        }

        // The old hover is told after the new one has answered: who consumes is known only from the answer
        IUIInputHandler* previous = _tracker.SetHover(event.which, result.handler);
        if (previous != nullptr && previous != result.handler) {
            previous->OnPointerLeave(event.which);
        }
        EndDispatch();

        if (!result.consumed) {
            SDLEvents::MouseMotionEvent::Emit(event);
        }
        return result.consumed;
    }

    void UIInput::EndHover(uint32_t which) {
        BeginDispatch();
        if (IUIInputHandler* previous = _tracker.SetHover(which, nullptr)) {
            previous->OnPointerLeave(which);
        }
        EndDispatch();
    }

    bool UIInput::DispatchMouseWheel(const SDL_MouseWheelEvent& event) {
        NotePointerInput();
        if (_observer != nullptr) {
            _observer->OnWheelTurned(event);
        }
        BeginDispatch();
        const bool consumed = Walk(event, event.mouse_x, event.mouse_y, &IUIInputHandler::OnMouseWheel, nullptr).consumed;
        EndDispatch();

        if (!consumed) {
            SDLEvents::MouseWheelEvent::Emit(event);
        }
        return consumed;
    }

    bool UIInput::DispatchBack() {
        BeginDispatch();
        bool taken = false;
        for (size_t i = 0; i < _entries.size() && !taken; ++i) {
            IUIInputHandler* handler = _entries[i].handler;
            if (handler == nullptr) {
                continue;
            }
            // Asked before OnBack(), which may destroy the handler
            const bool blocks = handler->BlocksBack();
            taken = handler->OnBack();
            if (blocks) {
                break;
            }
        }
        EndDispatch();
        return taken;
    }

    void UIInput::Insert(const Entry& entry) {
        // Descending by order; a later registered handler goes in front of the ones with the same order
        auto position = eastl::find_if(_entries.begin(), _entries.end(), [&](const Entry& other) { return other.order <= entry.order; });
        _entries.insert(position, entry);
    }

    void UIInput::ApplyDeferredChanges() {
        _entries.erase(eastl::remove_if(_entries.begin(), _entries.end(), [](const Entry& entry) { return entry.handler == nullptr; }), _entries.end());

        for (const Entry& entry : _registeredDuringDispatch) {
            Insert(entry);
        }
        _registeredDuringDispatch.clear();
    }

}  // namespace BECore
