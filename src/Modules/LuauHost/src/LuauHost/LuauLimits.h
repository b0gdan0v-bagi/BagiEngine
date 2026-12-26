#pragma once

#include <BECore/Logger/LogRingBuffer.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <cstddef>
#include <cstdint>

struct lua_State;

namespace BECore {

    /// What the scripts of one VM may take (CLAUDE.md, "Limits"); a limit of 0 is off
    struct LuauLimits {
        /// Safepoints (calls, returns, loop turns) of one entry from C++: the same verdict on every machine
        uint64_t callSteps = 5'000'000;
        /// The backstop for native work between safepoints, which steps do not see
        double callMilliseconds = 1000.0;
        /// Summed over the method and event calls of one frame
        uint64_t frameSteps = 20'000'000;
        double frameMilliseconds = 2000.0;
        /// The blocks the VM holds, what is not yet collected included
        size_t memoryBytes = size_t{64} * 1024 * 1024;
        /// The nodes `self:spawn` and `self:clone` made that are in the scene, over all its scripts, a subtree counting each of its nodes
        size_t spawnedNodes = 4096;
        /// The calls of `self:spawn` and `self:clone` in one frame
        uint32_t frameSpawns = 1024;
        /// The UI variables there may be for `bagi.vars.set` to add one: the table outlives the scene, and each may hold a whole text
        size_t variables = 4096;
    };

    /// Which limit stopped the scripts
    CORE_ENUM(LuauLimit, uint8_t, None, CallSteps, CallTime, FrameSteps, FrameTime, Memory)

    /// What an entry counts against: its own allowance alone, or the frame's too
    CORE_ENUM(LuauAllowance, uint8_t, Call, Frame)

    /// What `print` does with a line: writes it, says that the frame has had enough, or drops it
    CORE_ENUM(LuauPrint, uint8_t, Write, Notice, Drop)

    /// The subscriptions of `self:on` one instance holds: each is memory of the engine, which the memory cap does not count
    inline constexpr size_t kMaxSubscriptionsPerInstance = 256;
    /// The lines `print` writes in one frame
    inline constexpr uint32_t kMaxPrintLinesPerFrame = 100;
    /// Where `print` cuts a line: what a cell of the log ring takes
    inline constexpr size_t kMaxPrintLineBytes = LogEntry::kMaxMessageSize - 1;
    /// A script file over this is not read: compiling is outside the memory cap
    inline constexpr size_t kMaxScriptSourceBytes = size_t{1024} * 1024;
    /// The product of the lengths of a text and of what is searched in it: a search compares natively, with no safepoint
    inline constexpr uint64_t kMaxSearchWork = uint64_t{1} << 26;

    /**
     * @brief The budgets of one VM as they are being spent
     *
     * An allowance belongs to an outermost entry from C++, and a nested one shares it. A limit that trips stays tripped until the
     * outermost entry returns.
     */
    class LuauGuard {
    public:
        explicit LuauGuard(const LuauLimits& limits) : _limits(limits) {}

        [[nodiscard]] const LuauLimits& GetLimits() const {
            return _limits;
        }

        /// Between entries only
        void SetLimits(const LuauLimits& limits) {
            _limits = limits;
        }

        /// Before a protected call: the memory cap is enforced from here. Returns what `Leave` takes
        [[nodiscard]] bool Enter(LuauAllowance allowance);
        void Leave(bool enforced);

        /// Counts a safepoint; true when a limit has tripped, and then at every later one of the entry
        [[nodiscard]] bool Step();

        /// Stops the enforcement of the memory cap, for code a Lua error must not jump over; returns what `Resume` takes
        [[nodiscard]] bool Suspend() {
            return std::exchange(_enforced, false);
        }

        void Resume(bool enforced) {
            _enforced = enforced;
        }

        /// Whether a VM that holds @p held bytes may take @p grown more, as a new block of @p block bytes
        [[nodiscard]] bool AllowGrowth(size_t held, size_t grown, size_t block);

        /// True once after a refused allocation, at an entry that is not nested: what the failed call held is garbage then
        [[nodiscard]] bool TakeCollectionDue() {
            return _depth == 0 && std::exchange(_collectionDue, false);
        }

        /// What tripped in the running entry, or in the last one
        [[nodiscard]] LuauLimit Tripped() const {
            return _tripped;
        }

        [[nodiscard]] bool IsFrameBudgetSpent() const;

        /// Counts a line of `print` in the running frame
        [[nodiscard]] LuauPrint TakePrintLine();

        /// `chunk:line: script limit: ...` of the tripped limit, the line being the one @p state runs at the first ask
        [[nodiscard]] const String& Message(lua_State* state);

        /// Whether the message names a line
        [[nodiscard]] bool HasPosition() const {
            return _positioned;
        }

    private:
        /// The first limit to trip is the one the entry reports
        void Trip(LuauLimit limit);
        void ReadClock();
        [[nodiscard]] bool IsFrameStepsSpent() const;
        [[nodiscard]] bool IsFrameTimeSpent() const;
        [[nodiscard]] String Describe() const;

        LuauLimits _limits;
        String _message;
        uint64_t _steps = 0;
        /// The tick the outermost entry began at
        uint64_t _start = 0;
        uint64_t _frame = 0;
        uint64_t _frameSteps = 0;
        uint64_t _frameTicks = 0;
        uint64_t _printFrame = 0;
        uint32_t _printed = 0;
        /// Safepoints left until the clock is read
        uint32_t _untilClock = 0;
        uint32_t _depth = 0;
        LuauLimit _tripped = LuauLimit::None;
        bool _enforced = false;
        /// The outermost entry counts against the frame
        bool _framed = false;
        /// The outermost entry reads the clock
        bool _timed = false;
        bool _positioned = false;
        bool _collectionDue = false;
    };

}  // namespace BECore
