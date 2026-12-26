#pragma once

#include <BECore/Types/Types.h>
#include <SDL3/SDL_hints.h>

namespace BECore {

    /// What turns on an SDL hint that is a switch
    inline constexpr const char* kHintEnabled = "1";

    /// Sets an SDL hint for the length of a scope and puts the previous value back
    class ScopedHint {
    public:
        ScopedHint(const char* name, const char* value) : _name(name) {
            if (const char* previous = SDL_GetHint(name)) {
                _previous = String(previous);
            }
            SDL_SetHint(name, value);
        }
        ~ScopedHint() {
            if (_previous) {
                SDL_SetHint(_name, _previous->c_str());
            } else {
                SDL_ResetHint(_name);
            }
        }

        ScopedHint(const ScopedHint&) = delete;
        ScopedHint& operator=(const ScopedHint&) = delete;

    private:
        const char* _name;
        Optional<String> _previous;
    };

}  // namespace BECore
