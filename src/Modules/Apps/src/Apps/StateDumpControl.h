#pragma once

#include <BECore/Memory/ArenaAllocator.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Reflection/TextView.h>
#include <BECore/Types/Types.h>

namespace BECore {

    class ControlService;
    class ScenarioControl;

    /// One thing a dump does not hold, as `state_dump` and `state_load` answer it: views of the dump
    struct StateDumpRowAnswer {
        BE_CLASS(StateDumpRowAnswer)

        BE_REFLECT_FIELD TextView what;
        BE_REFLECT_FIELD TextView why;
    };

    /// `state_dump` and `state_load`; only the former answers `path`
    struct StateDumpAnswer {
        BE_CLASS(StateDumpAnswer)

        BE_REFLECT_FIELD PoolString app;
        BE_REFLECT_FIELD Optional<TextView> path;
        BE_REFLECT_FIELD ArenaVector<StateDumpRowAnswer> unsaved;
    };

    /**
     * @brief Registers `state_dump` and `state_load` in @p service: a dump of the running app (`Dump/CLAUDE.md`) written to a file, and loaded back.
     *
     * Both take {path}, a path of the host that ends in kStateDumpExtension. `state_dump` answers {app, path, unsaved: [{what, why}]} and
     * `state_load` {app, unsaved}. Errors: invalid_params (no such path; a load while a session or a scenario is recorded), not_playing (the scenes are edited),
     * no_active_app, dump_version (a dump of another build or app), dump_invalid (a file that cannot be taken whole, the app untouched) and
     * dump_failed (the disk).
     *
     * On the real clock a dump is answered at the end of the frame that serves the request, so the call waits as a deferred one does.
     * @p scenarios, which outlives @p service, says whether a scenario is recorded; null is CoreManager::GetScenarios().
     */
    void RegisterStateDumpControl(ControlService& service, const ScenarioControl* scenarios = nullptr);

}  // namespace BECore
