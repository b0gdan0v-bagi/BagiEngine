#include "LuauLimits.h"

#include <BECore/Memory/FrameArena.h>
#include <BECore/Profiler/ProfilerClock.h>
#include <lua.h>

namespace BECore {

    namespace {

        /// How many safepoints pass between two reads of the clock: a read costs more than a safepoint may
        constexpr uint32_t kStepsPerClockRead = 128;

        /// A block of at least this size makes the next safepoint read the clock: filling it may have taken long
        constexpr size_t kBigBlockBytes = size_t{64} * 1024;

        double Milliseconds(uint64_t ticks) {
            return ProfilerClock::ToNanoseconds(ticks) / ProfilerClock::kNanosecondsPerMillisecond;
        }

    }  // namespace

    bool LuauGuard::Enter(LuauAllowance allowance) {
        if (_depth++ == 0) {
            _tripped = LuauLimit::None;
            _message.clear();
            _positioned = false;
            _steps = 0;
            _untilClock = kStepsPerClockRead;
            _framed = allowance == LuauAllowance::Frame;
            _timed = _limits.callMilliseconds > 0.0 || (_framed && _limits.frameMilliseconds > 0.0);
            _start = _timed ? ProfilerClock::Now() : 0;
            if (_framed) {
                if (const uint64_t frame = FrameArena::GetFrameNumber(); frame != _frame) {
                    _frame = frame;
                    _frameSteps = 0;
                    _frameTicks = 0;
                }
                if (IsFrameStepsSpent()) {
                    Trip(LuauLimit::FrameSteps);
                } else if (IsFrameTimeSpent()) {
                    Trip(LuauLimit::FrameTime);
                }
            }
        }
        return std::exchange(_enforced, true);
    }

    void LuauGuard::Leave(bool enforced) {
        _enforced = enforced;
        if (--_depth == 0 && _framed) {
            _frameSteps += _steps;
            if (_timed) {
                _frameTicks += ProfilerClock::Now() - _start;
            }
        }
    }

    bool LuauGuard::Step() {
        if (_tripped != LuauLimit::None) {
            return true;
        }
        ++_steps;
        if (_limits.callSteps != 0 && _steps > _limits.callSteps) {
            Trip(LuauLimit::CallSteps);
        } else if (_framed && _limits.frameSteps != 0 && _frameSteps + _steps > _limits.frameSteps) {
            Trip(LuauLimit::FrameSteps);
        } else if (--_untilClock == 0) {
            ReadClock();
        }
        return _tripped != LuauLimit::None;
    }

    void LuauGuard::ReadClock() {
        _untilClock = kStepsPerClockRead;
        if (!_timed) {
            return;
        }
        const uint64_t taken = ProfilerClock::Now() - _start;
        if (_limits.callMilliseconds > 0.0 && Milliseconds(taken) > _limits.callMilliseconds) {
            Trip(LuauLimit::CallTime);
        } else if (_framed && _limits.frameMilliseconds > 0.0 && Milliseconds(_frameTicks + taken) > _limits.frameMilliseconds) {
            Trip(LuauLimit::FrameTime);
        }
    }

    bool LuauGuard::AllowGrowth(size_t held, size_t grown, size_t block) {
        if (_enforced && _limits.memoryBytes != 0 && held + grown > _limits.memoryBytes) {
            Trip(LuauLimit::Memory);
            _collectionDue = true;
            return false;
        }
        if (block >= kBigBlockBytes) {
            _untilClock = 1;
        }
        return true;
    }

    void LuauGuard::Trip(LuauLimit limit) {
        if (_tripped == LuauLimit::None) {
            _tripped = limit;
        }
    }

    bool LuauGuard::IsFrameStepsSpent() const {
        return _limits.frameSteps != 0 && _frameSteps >= _limits.frameSteps;
    }

    bool LuauGuard::IsFrameTimeSpent() const {
        return _limits.frameMilliseconds > 0.0 && Milliseconds(_frameTicks) >= _limits.frameMilliseconds;
    }

    bool LuauGuard::IsFrameBudgetSpent() const {
        // The running entry is not in the totals yet
        if (_depth > 0 && (_tripped == LuauLimit::FrameSteps || _tripped == LuauLimit::FrameTime)) {
            return true;
        }
        return _frame == FrameArena::GetFrameNumber() && (IsFrameStepsSpent() || IsFrameTimeSpent());
    }

    LuauPrint LuauGuard::TakePrintLine() {
        if (const uint64_t frame = FrameArena::GetFrameNumber(); frame != _printFrame) {
            _printFrame = frame;
            _printed = 0;
        }
        if (_printed > kMaxPrintLinesPerFrame) {
            return LuauPrint::Drop;
        }
        return ++_printed > kMaxPrintLinesPerFrame ? LuauPrint::Notice : LuauPrint::Write;
    }

    const String& LuauGuard::Message(lua_State* state) {
        if (_message.empty()) {
            lua_Debug frame = {};
            for (int level = 0; !_positioned && lua_getinfo(state, level, "sl", &frame) != 0; ++level) {
                if (frame.currentline > 0) {
                    _message = Format("{}:{}: script limit: {}", frame.short_src, frame.currentline, Describe());
                    _positioned = true;
                }
            }
            if (!_positioned) {
                _message = Format("script limit: {}", Describe());
            }
        }
        return _message;
    }

    String LuauGuard::Describe() const {
        switch (_tripped) {
            case LuauLimit::CallSteps:
                return Format("the call ran more than {} steps", _limits.callSteps);
            case LuauLimit::CallTime:
                return Format("the call ran longer than {} ms", _limits.callMilliseconds);
            case LuauLimit::FrameSteps:
                return Format("the scripts of the frame ran more than {} steps", _limits.frameSteps);
            case LuauLimit::FrameTime:
                return Format("the scripts of the frame ran longer than {} ms", _limits.frameMilliseconds);
            case LuauLimit::Memory:
                return Format("the scripts hold more than {} bytes", _limits.memoryBytes);
            case LuauLimit::None:
                break;
        }
        return {};
    }

}  // namespace BECore
