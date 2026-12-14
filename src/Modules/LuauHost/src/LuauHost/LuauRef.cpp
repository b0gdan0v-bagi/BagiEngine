#include "LuauRef.h"

#include <lua.h>

namespace BECore {

    LuauRef::LuauRef(LuauRef&& other) noexcept : _state(std::exchange(other._state, nullptr)), _id(std::exchange(other._id, 0)) {}

    LuauRef& LuauRef::operator=(LuauRef&& other) noexcept {
        if (this != &other) {
            Reset();
            _state = std::exchange(other._state, nullptr);
            _id = std::exchange(other._id, 0);
        }
        return *this;
    }

    void LuauRef::Reset() {
        if (_state != nullptr) {
            lua_unref(_state, _id);
            _state = nullptr;
            _id = 0;
        }
    }

}  // namespace BECore
