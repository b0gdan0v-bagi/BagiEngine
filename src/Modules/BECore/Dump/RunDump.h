#pragma once

#include <BECore/Dump/StateDump.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/Time/Time.h>
#include <BECore/Types/Types.h>
#include <BECore/UI/UIWindows.h>
#include <expected>
#include <pugixml.hpp>

namespace BECore {

    /// The bounds of the fixed step a dump is taken with: they limit the steps one frame runs after a load
    inline constexpr double kMinDumpFixedDeltaTime = 1.0 / 10000.0;
    inline constexpr double kMaxDumpFixedDeltaTime = 1.0;

    /// Appends to @p body the parts of the run that no node holds, as the services of CoreManager have them: the clock, the UI variables and the windows
    void AppendRunDump(pugi::xml_node body);

    /// Those parts of a dump as data, read whole before anything live is touched
    class RunDump {
    public:
        [[nodiscard]] static std::expected<RunDump, StateDumpError> Read(pugi::xml_node body);

        /// Before the scenes are applied, so that a component which reads the time when it is attached reads that of the dump
        void ApplyClock() const;

        /// After the scenes are applied and the restart is over, so that what was written on the way does not stay. No window events
        void ApplyUi() const;

    private:
        Time::State _clock;
        Vector<Pair<PoolString, String>> _vars;
        Vector<UIOpenWindow> _stack;
        Vector<UIQueuedWindow> _queue;
    };

}  // namespace BECore
