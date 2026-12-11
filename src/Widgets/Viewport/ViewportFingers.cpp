#include "ViewportFingers.h"

#include <SDL3/SDL_events.h>
#include <cmath>

namespace BECore {

    namespace {

        bool IsFinite(Vec2 v) {
            return std::isfinite(v.x) && std::isfinite(v.y);
        }

        size_t PlaceOf(uint32_t which) {
            return which - kFingerPointerBase;
        }

    }  // namespace

    void ViewportFingers::OnEvent(const SDL_Event& event, Vec2 origin, Vec2 size) {
        switch (event.type) {
            case SDL_EVENT_FINGER_DOWN:
            case SDL_EVENT_FINGER_MOTION:
            case SDL_EVENT_FINGER_UP:
            case SDL_EVENT_FINGER_CANCELED:
                break;
            default:
                return;
        }
        const SDL_TouchFingerEvent& finger = event.tfinger;
        if (!IsWindowFinger(finger)) {
            return;
        }

        if (event.type == SDL_EVENT_FINGER_UP || event.type == SDL_EVENT_FINGER_CANCELED) {
            _fingers.End(finger.fingerID);
            return;
        }

        const Vec2 place{origin.x + finger.x * size.x, origin.y + finger.y * size.y};
        if (!IsFinite(place)) {
            return;
        }
        if (event.type == SDL_EVENT_FINGER_DOWN) {
            // SDL cancels a repeated down first, so a known finger here only takes the new place
            if (!_fingers.Find(finger.fingerID) && _fingers.Count() >= kViewportMaxFingers) {
                return;
            }
            if (const Optional<uint32_t> which = _fingers.Begin(finger.fingerID)) {
                _places[PlaceOf(*which)] = place;
            }
            return;
        }
        if (const Optional<uint32_t> which = _fingers.Find(finger.fingerID)) {
            _places[PlaceOf(*which)] = place;
        }
    }

    void ViewportFingers::Clear() {
        _fingers = FingerPointers();
    }

    Vec2 ViewportFingers::Position(size_t k) const {
        if (const Optional<uint32_t> which = _fingers.At(k)) {
            return _places[PlaceOf(*which)];
        }
        return Vec2{};
    }

}  // namespace BECore
