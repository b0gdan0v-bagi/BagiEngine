#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/Profiler/ProfileSite.h>
#include <BECore/Profiler/ProfileZone.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <BECore/Utils/Singleton.h>
#include <cstdint>

struct lua_State;

namespace BECore {

    /// The methods of a script class its component calls, by their names
    CORE_ENUM(ScriptHook, uint8_t, start, update, fixedUpdate, stop, save, restore)

    /// What one hook, or the handlers of one event, of a script file took. Made once per (path, hook) and never freed
    struct ScriptHookProfile {
        PoolString path;
        /// The name of the method, or of the event's type
        PoolString hook;
        uint64_t calls = 0;
        /// Ticks of ProfilerClock, what a call did itself included
        uint64_t totalTicks = 0;
        uint64_t maxTicks = 0;
#if BE_PROFILER
        /// Named `path:hook`. Backends keep its address
        ProfileSite zone{};
#endif
    };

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
     * Off until asked. While on, hooks are counted per script file, and the interrupt of a VM charges the time since its last
     * safepoint to the script function on top, so time inside engine code a script calls is that function's. Main thread only.
     */
    class ScriptProfiler final : public Singleton<ScriptProfiler> {
    public:
        /// Whether profiling is on; asking does not make the instance
        [[nodiscard]] static bool IsRecording() {
            return IsInstanceCreated() && GetInstance()._enabled;
        }

        /// Takes effect at the next safepoint; nothing before the switch is charged
        void SetEnabled(bool enabled);

        /// Drops what was recorded
        void Reset();

        /// The row of a hook of the script at @p path, made at the first ask; it stays for the life of the process
        [[nodiscard]] ScriptHookProfile& HookOf(StringView path, StringView hook);

        /// In the order they were made, those not called since the last Reset() included
        [[nodiscard]] const Vector<UniquePtr<ScriptHookProfile>>& GetHooks() const {
            return _hooks;
        }

        /// To be called at every entry from C++ into a VM: starts the time the next safepoint charges
        static void EnterVm();

        /// To be called by the interrupt of a VM at each safepoint of its script code; charges the time while profiling is on
        static void Safepoint(lua_State* thread) {
            if (IsRecording()) {
                GetInstance().Sample(thread);
            }
        }

        /// In the order they were first seen
        [[nodiscard]] const Vector<ScriptFunctionProfile>& GetFunctions() const {
            return _functions;
        }

    private:
        friend class Singleton<ScriptProfiler>;
        ScriptProfiler() = default;

        void Sample(lua_State* thread);
        ScriptFunctionProfile& FunctionOf(StringView path, StringView name, int line);

        Vector<ScriptFunctionProfile> _functions;
        /// The places in `_functions` of the rows of one chunk. Rows hold copies: the VM's own texts die with a reload and with the VM
        HashMap<String, Vector<uint32_t>> _byPath;
        Vector<UniquePtr<ScriptHookProfile>> _hooks;
        uint64_t _mark = 0;
        bool _enabled = false;
    };

    /// One call of a hook: counted while profiling is on, and a profiler zone of the row's name in a build with zones
    class ScriptHookScope {
    public:
        explicit ScriptHookScope(ScriptHookProfile& hook);
        ~ScriptHookScope();

        ScriptHookScope(const ScriptHookScope&) = delete;
        ScriptHookScope& operator=(const ScriptHookScope&) = delete;

    private:
        /// Null while profiling is off
        ScriptHookProfile* _counted = nullptr;
        uint64_t _begin = 0;
#if BE_PROFILER
        ProfileZone _zone;
#endif
    };

}  // namespace BECore
