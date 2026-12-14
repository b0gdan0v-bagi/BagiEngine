#include "ScriptProfiler.h"

#include <BECore/Profiler/ProfilerClock.h>
#include <lua.h>

namespace BECore {

    void ScriptProfiler::Reset() {
        _functions.clear();
        _byPath.clear();
        // The rows stay: a zone's site lives in each
        for (const UniquePtr<ScriptHookProfile>& row : _hooks) {
            row->calls = 0;
            row->totalTicks = 0;
            row->maxTicks = 0;
        }
    }

    ScriptHookProfile& ScriptProfiler::HookOf(StringView path, StringView hook) {
        const PoolString file = PoolString::Intern(path);
        const PoolString method = PoolString::Intern(hook);
        for (const UniquePtr<ScriptHookProfile>& row : _hooks) {
            if (row->path == file && row->hook == method) {
                return *row;
            }
        }
        UniquePtr<ScriptHookProfile> row = MakeUnique<ScriptHookProfile>();
        row->path = file;
        row->hook = method;
#if BE_PROFILER
        const PoolString zone = PoolString::Intern("{}:{}"_format(path, hook));
        row->zone = ProfileSite{zone.CStr(), method.CStr(), file.CStr(), 0, 0};
#endif
        return *_hooks.emplace_back(std::move(row));
    }

    ScriptHookScope::ScriptHookScope(ScriptHookProfile& hook)
#if BE_PROFILER
        : _zone(hook.zone)
#endif
    {
        if (ScriptProfiler::IsRecording()) {
            _counted = &hook;
            _begin = ProfilerClock::Now();
        }
    }

    ScriptHookScope::~ScriptHookScope() {
        if (_counted == nullptr) {
            return;
        }
        const uint64_t taken = ProfilerClock::Now() - _begin;
        ++_counted->calls;
        _counted->totalTicks += taken;
        _counted->maxTicks = std::max(_counted->maxTicks, taken);
    }

    void ScriptProfiler::SetEnabled(bool enabled) {
        _enabled = enabled;
        if (enabled) {
            _mark = ProfilerClock::Now();
        }
    }

    void ScriptProfiler::EnterVm() {
        if (IsRecording()) {
            GetInstance()._mark = ProfilerClock::Now();
        }
    }

    // Runs inside the VM's interrupt: it must not raise
    void ScriptProfiler::Sample(lua_State* thread) {
        const uint64_t now = ProfilerClock::Now();
        lua_Debug frame = {};
        for (int level = 0; lua_getinfo(thread, level, "sn", &frame) != 0; ++level) {
            if (StringView(frame.what) == "C") {
                continue;
            }
            StringView path(frame.source);
            // The '=' that makes messages keep the chunk name as it is
            if (!path.empty() && path.front() == '=') {
                path.remove_prefix(1);
            }
            ScriptFunctionProfile& row = FunctionOf(path, frame.name != nullptr ? StringView(frame.name) : StringView(), frame.linedefined);
            row.selfTicks += now - _mark;
            ++row.samples;
            break;
        }
        _mark = now;
    }

    ScriptFunctionProfile& ScriptProfiler::FunctionOf(StringView path, StringView name, int line) {
        auto found = _byPath.find(path);
        if (found == _byPath.end()) {
            found = _byPath.emplace(String(path), Vector<uint32_t>{}).first;
        }
        for (const uint32_t index : found->second) {
            ScriptFunctionProfile& row = _functions[index];
            if (row.line == line && StringView(row.name) == name) {
                return row;
            }
        }
        found->second.push_back(static_cast<uint32_t>(_functions.size()));
        return _functions.emplace_back(ScriptFunctionProfile{String(path), String(name), line});
    }

}  // namespace BECore
