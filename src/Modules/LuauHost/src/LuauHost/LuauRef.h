#pragma once

struct lua_State;

namespace BECore {

    /**
     * @brief A value a `LuauVm` keeps for C++ (a class, an instance, what a method returned), released when dropped
     *
     * Empty holds nothing and stands for `nil`. The VM must outlive it. Dropping it while a script runs is safe: what a call
     * works on is on the VM's stack.
     */
    class LuauRef {
    public:
        LuauRef() = default;
        LuauRef(LuauRef&& other) noexcept;
        LuauRef& operator=(LuauRef&& other) noexcept;
        ~LuauRef() {
            Reset();
        }

        LuauRef(const LuauRef&) = delete;
        LuauRef& operator=(const LuauRef&) = delete;

        void Reset();

        explicit operator bool() const {
            return _state != nullptr;
        }

    private:
        friend class LuauBinding;
        friend class LuauVm;

        LuauRef(lua_State* state, int id) : _state(state), _id(id) {}

        /// The main thread of the VM: the one a release goes through
        lua_State* _state = nullptr;
        /// Its registry reference; 0 is the reference of `nil`
        int _id = 0;
    };

}  // namespace BECore
