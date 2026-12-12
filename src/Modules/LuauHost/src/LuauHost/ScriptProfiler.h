#pragma once

#include <BECore/Types/Types.h>
#include <BECore/Utils/Singleton.h>
#include <cstdint>

struct lua_State;

namespace BECore {

    /// What one script function took, as the safepoints of the VMs saw it
    struct ScriptFunctionProfile {
        /// The chunk name
        String path;
        /// Empty for the chunk itself and for an anonymous function
        String name;
        /// The line it is defined at
        int line = 0;
        /// Ticks of ProfilerClock, the functions it called left out
        uint64_t selfTicks = 0;
        uint64_t samples = 0;
    };

    /**
     * @brief Where the time of scripts goes, over every VM of the process
     *
     * Off until asked. While on, the interrupt of a VM charges the time since its last safepoint to the script function on top, so
     * time inside engine code a script calls is that function's. Main thread only.
     */
    class ScriptProfiler final : public Singleton<ScriptProfiler> {
    public:
        /// Whether profiling is on; asking does not make the instance
        [[nodiscard]] static bool IsRecording() {
            return IsInstanceCreated() && GetInstance()._enabled;
        }

        /// Takes effect at the next entry into a VM
        void SetEnabled(bool enabled) {
            _enabled = enabled;
        }

        /// Drops what was recorded
        void Reset();

        /// To be called at every entry from C++ into a VM: sets or clears its interrupt and starts the time the next safepoint charges
        static void EnterVm(lua_State* thread);

        /// In the order they were first seen
        [[nodiscard]] const Vector<ScriptFunctionProfile>& GetFunctions() const {
            return _functions;
        }

    private:
        friend class Singleton<ScriptProfiler>;
        ScriptProfiler() = default;

        static void Interrupt(lua_State* thread, int gc);
        void Sample(lua_State* thread);
        ScriptFunctionProfile& FunctionOf(StringView path, StringView name, int line);

        Vector<ScriptFunctionProfile> _functions;
        /// The places in `_functions` of the rows of one chunk. Rows hold copies: the VM's own texts die with a reload and with the VM
        HashMap<String, Vector<uint32_t>> _byPath;
        uint64_t _mark = 0;
        bool _enabled = false;
    };

}  // namespace BECore
