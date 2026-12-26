#include "Time.h"

#include <BECore/Time/PlayPause.h>
#include <cmath>

namespace BECore {

    void Time::Tick(PassKey<Application>) {
        TickAt(Clock::now());
    }

    void Time::TickAt(Clock::time_point now) {
        const double elapsed = _lastTick ? std::chrono::duration<double>(now - *_lastTick).count() : 0.0;
        _lastTick = now;
        const double seconds = elapsed * _timeScale;
        AdvanceBy(_afterWait ? std::min(seconds, kDefaultStepSeconds) : seconds);
    }

    void Time::Advance(double seconds) {
        AdvanceAt(seconds, Clock::now());
    }

    void Time::AdvanceAt(double seconds, Clock::time_point now) {
        if (_lastTick) {
            _lastTick = now;
        }
        AdvanceBy(seconds);
    }

    void Time::Hold(Clock::time_point now) {
        _lastTick = now;
        _deltaTime = 0.0f;
        _fixedStepCount = 0;
        _afterWait = false;
    }

    double Time::SkipWait(Clock::time_point now, double awaitedGameSeconds) {
        if (!_lastTick) {
            return 0.0;
        }
        const double slept = std::max(std::chrono::duration<double>(now - *_lastTick).count() * _timeScale, 0.0);
        const double credited = awaitedGameSeconds > 0.0 ? std::min(slept, awaitedGameSeconds) : 0.0;
        _lastTick = now;
        _totalTime += credited;
        _deltaTime = 0.0f;
        _fixedStepCount = 0;
        _afterWait = true;
        return credited;
    }

    void Time::Rebase(Clock::time_point now) {
        if (_lastTick) {
            _lastTick = now;
        }
    }

    void Time::AdvanceBy(double seconds) {
        const double frameTime = !(seconds > 0.0) ? 0.0 : std::min(seconds, kMaxFrameTime);  // std::clamp would pass a NaN through

        _deltaTime = static_cast<float>(frameTime);
        _totalTime += frameTime;
        ++_frameCount;

        _accumulator += frameTime;
        _fixedStepCount = static_cast<uint32_t>(_accumulator / _fixedDeltaTime);
        _accumulator -= static_cast<double>(_fixedStepCount) * _fixedDeltaTime;
        _afterWait = false;
    }

    void Time::Reset() {
        _lastTick.reset();
        _accumulator = 0.0;
        _totalTime = 0.0;
        _deltaTime = 0.0f;
        _frameCount = 0;
        _fixedStepCount = 0;
        _timeScale = kNormalTimeScale;
        _afterWait = false;
    }

    Time::State Time::GetState() const {
        return {_totalTime, _frameCount, _accumulator, _fixedDeltaTime, _timeScale};
    }

    void Time::SetState(const State& state) {
        _totalTime = state.totalTime;
        _frameCount = state.frameCount;
        _accumulator = state.accumulator;
        _fixedDeltaTime = state.fixedDeltaTime;
        _timeScale = state.timeScale;
        _deltaTime = 0.0f;
        _fixedStepCount = 0;
        _afterWait = false;
    }

    void Time::SetTimeScale(double scale) {
        if (!std::isnan(scale)) {
            _timeScale = std::clamp(scale, kMinTimeScale, kMaxTimeScale);
        }
    }

    double Time::GetTimeScale() const {
        return _timeScale;
    }

    void Time::SetFixedDeltaTime(double seconds) {
        EXPECT(seconds > 0.0, "Time: the fixed step has to be positive");
        if (seconds > 0.0) {
            _fixedDeltaTime = seconds;
        }
    }

    float Time::GetDeltaTime() const {
        return _deltaTime;
    }

    double Time::GetTotalTime() const {
        return _totalTime;
    }

    uint64_t Time::GetFrameCount() const {
        return _frameCount;
    }

    float Time::GetFixedDeltaTime() const {
        return static_cast<float>(_fixedDeltaTime);
    }

    uint32_t Time::GetFixedStepCount() const {
        return _fixedStepCount;
    }

}  // namespace BECore
