// The one source of the module that sees the VM's own structures: Luau has no call that reads or sets the state of `math.random`

#include <LuauHost/LuauVm.h>
// Sorted after the engine's headers, which its short function-like macros must not reach
#include <lstate.h>

namespace BECore {

    uint64_t LuauVm::GetRandomState() const {
        return _state->global->rngstate;
    }

    void LuauVm::SetRandomState(uint64_t state) {
        _state->global->rngstate = state;
    }

}  // namespace BECore
