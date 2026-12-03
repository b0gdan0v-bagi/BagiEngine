#include "FrameDemand.h"

#include <BECore/Time/FrameWake.h>
#include <cmath>

namespace BECore {

    namespace {

        template <typename T>
        [[nodiscard]] Optional<T> Earlier(const Optional<T>& first, const Optional<T>& second) {
            if (!first) {
                return second;
            }
            if (!second) {
                return first;
            }
            return std::min(*first, *second);
        }

    }  // namespace

    FrameToken::FrameToken(FrameDemand& demand, AnimationFrameClass frameClass) noexcept : _demand(&demand), _frameClass(frameClass) {}

    FrameToken::FrameToken(FrameToken&& other) noexcept : _demand(std::exchange(other._demand, nullptr)), _frameClass(other._frameClass) {}

    FrameToken& FrameToken::operator=(FrameToken&& other) noexcept {
        if (this != &other) {
            Release();
            _demand = std::exchange(other._demand, nullptr);
            _frameClass = other._frameClass;
        }
        return *this;
    }

    FrameToken::~FrameToken() {
        Release();
    }

    void FrameToken::Release() noexcept {
        if (FrameDemand* demand = std::exchange(_demand, nullptr)) {
            demand->Release(_frameClass);
        }
    }

    FrameToken FrameDemand::Hold(AnimationFrameClass frameClass) {
        ++_held[+frameClass];
        return FrameToken(*this, frameClass);
    }

    void FrameDemand::Release(AnimationFrameClass frameClass) noexcept {
        ASSERT(_held[+frameClass] > 0, "FrameDemand: a token given back that was not taken");
        --_held[+frameClass];
    }

    void FrameDemand::Need(AnimationFrameClass frameClass) {
        _needed[+frameClass] = true;
    }

    bool FrameDemand::IsDemanded(AnimationFrameClass frameClass) const {
        return _held[+frameClass] > 0 || _needed[+frameClass];
    }

    void FrameDemand::WakeAtGameTime(double totalTime) {
        if (!std::isnan(totalTime)) {
            _gameDeadline = Earlier(_gameDeadline, Optional<double>(totalTime));
        }
    }

    void FrameDemand::WakeAt(Clock::time_point when) {
        _wallDeadline = Earlier(_wallDeadline, Optional<Clock::time_point>(when));
    }

    void FrameDemand::Observe(Clock::time_point now) {
        _now = now;
        if (!_lastInput) {
            _lastInput = now;
        }
    }

    void FrameDemand::NoteInput(Clock::time_point now) {
        Observe(now);
        _lastInput = now;
    }

    void FrameDemand::SetLowPower(bool lowPower) {
        if (_params.lowPower != lowPower) {
            _params.lowPower = lowPower;
            Request();
        }
    }

    bool FrameDemand::IsDecorativeHeld() const {
        if (_params.mode != FramePacingMode::OnDemand) {
            return false;
        }
        if (_params.lowPower) {
            return true;
        }
        return _params.idleSeconds > 0.0 && _lastInput && std::chrono::duration<double>(_now - *_lastInput).count() >= _params.idleSeconds;
    }

    FramePlan FrameDemand::Plan(Clock::time_point now, const FrameSources& sources) {
        Observe(now);
        if (_params.mode == FramePacingMode::Always) {
            return {};
        }

        const Optional<Clock::time_point> wall = Earlier(_wallDeadline, sources.wallDeadline);
        Optional<double> gameLeft;
        if (!sources.gamePaused && sources.timeScale > 0.0) {
            Optional<double> own;
            if (_gameDeadline) {
                own = *_gameDeadline - sources.gameTime;
            }
            gameLeft = Earlier(own, sources.gameSecondsLeft);
        }

        const bool asked = FrameWake::IsRequested() || _requested || sources.eventsPending || sources.workPending || sources.fullRate || IsDemanded(AnimationFrameClass::Interactive) ||
                           IsDemanded(AnimationFrameClass::FiniteEffect) || (wall && *wall <= now) || (gameLeft && *gameLeft <= kGameTimeTolerance);
        if (asked) {
            _owedFrames = kSettleFrames + 1;  // this one and the ones that settle it
        }
        if (_owedFrames > 0) {
            return {};
        }

        Clock::duration wait = kMaxSleep;
        if (wall) {
            wait = std::min(wait, *wall - now);
        }
        double awaited = 0.0;
        if (gameLeft) {
            awaited = *gameLeft;
            const std::chrono::duration<double> untilThen(*gameLeft / sources.timeScale);
            if (untilThen < kMaxSleep) {  // compared before the conversion, which a far deadline would overflow
                wait = std::min(wait, std::chrono::ceil<Clock::duration>(untilThen));
            }
        }

        if (IsDemanded(AnimationFrameClass::DecorativeLoop) && !IsDecorativeHeld()) {
            const auto interval = std::chrono::ceil<Clock::duration>(std::chrono::duration<double>(_params.decorativeInterval));
            const Clock::duration untilDue = _frameStart ? *_frameStart + interval - now : Clock::duration::zero();
            if (untilDue <= Clock::duration::zero()) {
                return {};
            }
            return {.kind = FramePlanKind::Paced, .wait = std::min(wait, untilDue)};
        }
        return {.kind = FramePlanKind::Sleep, .wait = wait, .awaitedGameSeconds = awaited};
    }

    void FrameDemand::BeginFrame(Clock::time_point now) {
        Observe(now);
        _frameStart = now;
        FrameWake::Consume();
        _requested = false;
        _needed = {};
        _wallDeadline.reset();
        _gameDeadline.reset();
    }

    void FrameDemand::EndFrame() {
        if (_owedFrames > 0) {
            --_owedFrames;
        }
    }

    void FrameDemand::Reset() {
        _params = {};
        _needed = {};
        _wallDeadline.reset();
        _gameDeadline.reset();
        _lastInput.reset();
        _frameStart.reset();
        _now = {};
        _owedFrames = kSettleFrames;
        _requested = false;
        FrameWake::Consume();
    }

}  // namespace BECore
