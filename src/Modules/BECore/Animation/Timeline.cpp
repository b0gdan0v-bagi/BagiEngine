#include "Timeline.h"

#include <EASTL/sort.h>
#include <Generated/Timeline.gen.hpp>
#include <cmath>

namespace BECore {

    namespace {

        // A time that is negative or not finite counts as zero (a NaN would never finish, an infinity never be reached)
        float NonNegative(float seconds) {
            return std::isfinite(seconds) && seconds > 0.0f ? seconds : 0.0f;
        }

    }  // namespace

    Timeline& Timeline::Append(Timeline timeline) {
        return AddSub(_end, std::move(timeline));
    }

    Timeline& Timeline::Join(Timeline timeline) {
        return AddSub(_lastStart, std::move(timeline));
    }

    Timeline& Timeline::Insert(float at, Timeline timeline) {
        return AddSub(at, std::move(timeline));
    }

    Timeline& Timeline::AppendDelay(float seconds) {
        // A spacer calls nothing, so it is no clip: it only moves the end, and a `Join` after it starts where it starts
        _lastStart = _end;
        _end = std::min(_end + NonNegative(seconds), kMaxLength);
        return *this;
    }

    Timeline& Timeline::AppendCallback(MoveOnlyFunction<void()> callback) {
        return InsertCallback(_end, std::move(callback));
    }

    Timeline& Timeline::InsertCallback(float at, MoveOnlyFunction<void()> callback) {
        Clip clip;
        clip.isCallback = true;
        clip.callback = std::move(callback);
        return AddClip(at, std::move(clip));
    }

    Timeline& Timeline::Repeat(int count) {
        _repeat = std::max(count, 1);
        _endless = false;
        return *this;
    }

    float Timeline::GetDuration() const {
        if (_endless) {
            return _end > 0.0f ? std::numeric_limits<float>::infinity() : 0.0f;
        }
        return std::min(_end * static_cast<float>(_repeat), kMaxLength);
    }

    Timeline& Timeline::AddTween(float at, const TweenSettings& settings, TweenApply apply, MoveOnlyFunction<void()> jumped) {
        Clip clip;
        clip.delay = NonNegative(settings.delay);
        clip.length = NonNegative(settings.duration);
        clip.ease = settings.ease;
        clip.apply = std::move(apply);
        clip.callback = std::move(jumped);
        return AddClip(at, std::move(clip));
    }

    Timeline& Timeline::AddSub(float at, Timeline&& timeline) {
        // A parent holds a finite length: an endless sub-timeline plays one iteration
        if (timeline._endless) {
            timeline._endless = false;
            timeline._repeat = 1;
        }
        Clip clip;
        clip.length = timeline.GetDuration();
        clip.sub = MakeUnique<Timeline>(std::move(timeline));
        return AddClip(at, std::move(clip));
    }

    Timeline& Timeline::AddClip(float at, Clip&& clip) {
        clip.start = NonNegative(at);
        clip.order = _inserted++;
        _backOrderBuilt = false;
        _lastStart = clip.start;
        _end = std::max(_end, EndOf(clip));
        // Sorted by the next walk, not here: an insert into the middle moves every later clip, and a builder adds one track after another over one time line
        _isUnsorted = _isUnsorted || (!_clips.empty() && clip.start < _clips.back().start);
        _clips.push_back(std::move(clip));
        // The positions before the cursor may hold other clips now; the ones already done are skipped again
        _cursor = 0;
        return *this;
    }

    void Timeline::SortClips() {
        // `order` makes the key total, so equal starts keep the insertion order without a stable sort, which would allocate
        eastl::sort(_clips.begin(), _clips.end(), [](const Clip& left, const Clip& right) { return left.start != right.start ? left.start < right.start : left.order < right.order; });
        _isUnsorted = false;
    }

    void Timeline::Evaluate(float time) {
        Walk walk{_shouldStop};
        EvaluateWith(time, walk, false, false);
    }

    void Timeline::Seek(float time) {
        Walk walk{_shouldStop};
        if (std::isnan(time) || (_endless && !std::isfinite(time)) || walk.IsStopped()) {
            return;
        }
        Reset();
        EvaluateWith(time, walk, false, true);
    }

    void Timeline::EvaluateWith(float time, Walk& walk, bool reversed, bool silent) {
        if (_finished || std::isnan(time) || (_endless && !std::isfinite(time)) || walk.IsStopped()) {
            return;
        }
        _reversed = reversed;
        _silent = silent;
        time = std::max(time, 0.0f);

        if (_end <= 0.0f) {
            const uint32_t epoch = _epoch;
            VisitClips(0.0f, walk);
            if (_epoch == epoch) {
                _finished = !walk.IsStopped();
            }
            return;
        }

        // Decided once, from the duration the owner knows: the subtraction in `Run` can round a hair under `_end` in the last iteration,
        // and a call at `GetDuration()` must still finish every clip with its exact final value
        const bool finishing = time >= GetDuration();
        Run(static_cast<double>(time) - static_cast<double>(_iteration) * static_cast<double>(_end), finishing, walk);
    }

    void Timeline::Advance(float dt) {
        Walk walk{_shouldStop};
        if (_finished || walk.IsStopped()) {
            return;
        }
        _reversed = false;
        _silent = false;

        if (_end <= 0.0f) {
            const uint32_t epoch = _epoch;
            VisitClips(0.0f, walk);
            if (_epoch == epoch) {
                _finished = !walk.IsStopped();
            }
            return;
        }
        Run(_clock + static_cast<double>(NonNegative(dt)), false, walk);
    }

    void Timeline::SkipIterations(double& local, bool finishing, int period) {
        // Whole periods only, so what is left runs in the direction it would have
        const double span = static_cast<double>(_end) * period;
        const double asked = std::floor(local / span);
        double periods = asked;
        if (!_endless) {
            // A finishing call takes every period left: the rounding of `GetDuration()` can leave `local` many iterations short of them
            const double left = static_cast<double>((_repeat - 1 - _iteration) / period);
            periods = finishing ? left : std::min(asked, left);
        }
        if (periods < 1.0) {
            return;
        }
        // With every period of `local` taken, `fmod` gives the rest with no rounding
        local = finishing || periods < asked ? local - periods * span : std::fmod(local, span);
        const double next = _iteration + periods * period;
        _iteration = _endless && next >= kMaxEndlessIteration ? kMaxEndlessIteration + _iteration % period : static_cast<int>(next);
    }

    void Timeline::Run(double local, bool finishing, Walk& walk) {
        const double length = static_cast<double>(_end);
        const uint32_t epoch = _epoch;
        const int period = _yoyo ? 2 : 1;
        int walked = 0;  // iterations this call has closed; the first may have begun in an earlier one
        while (true) {
            if (!_endless && _iteration + 1 >= _repeat) {
                const bool reachesEnd = finishing || local >= length;
                _clock = local;
                VisitClips(reachesEnd ? _end : static_cast<float>(local), walk);
                if (_epoch == epoch) {
                    _finished = !walk.IsStopped() && reachesEnd;
                }
                return;
            }
            if (!finishing && local < length) {
                _clock = local;
                VisitClips(static_cast<float>(local), walk);
                return;
            }
            VisitClips(_end, walk);
            if (walk.IsStopped() || _epoch != epoch) {
                return;
            }
            RestartClips();
            ++_iteration;
            ++walked;
            if (_endless && _iteration >= kMaxEndlessIteration + period) {
                _iteration -= period;
            }
            local -= length;
            // A seek fires no callback and every later period writes what the first one wrote, so a seek far into a run does not walk them all
            const bool farSeek = _silent && _iteration == period && local > length * kMaxSeekWalk && (_endless || _repeat - 1 - _iteration > kMaxSeekWalk);
            // Only after a whole period walked here from its start: what it wrote is what every skipped one would have left
            const bool spent = walk.visits >= kMaxStepVisits && walked > period;
            if (farSeek || spent) {
                SkipIterations(local, finishing, period);
            }
        }
    }

    float Timeline::GetTime() const {
        // A long endless run of long iterations passes the largest float
        return static_cast<float>(std::min(static_cast<double>(_iteration) * static_cast<double>(_end) + _clock, static_cast<double>(kMaxLength)));
    }

    void Timeline::Reset() {
        ++_epoch;
        _clock = 0.0;
        _iteration = 0;
        _finished = false;
        RestartClips();
    }

    bool Timeline::IsBackward() const {
        if (_end <= 0.0f) {
            return _reversed;  // one call, no iterations to alternate
        }
        // A reversed pass plays the forward iteration `_repeat - 1 - _iteration` backwards, so its direction is flipped
        const int source = _reversed ? _repeat - 1 - _iteration : _iteration;
        return (_yoyo && (source & 1) != 0) != _reversed;
    }

    void Timeline::BuildBackwardOrder() {
        _backOrder.clear();
        for (size_t index = 0; index < _clips.size(); ++index) {
            _backOrder.push_back(index);
        }
        // The mirror of the forward order: the latest end is entered first, equal ends in reverse insertion order
        eastl::sort(_backOrder.begin(), _backOrder.end(), [this](size_t left, size_t right) {
            const float leftEnter = EnterTime(_clips[left], true);
            const float rightEnter = EnterTime(_clips[right], true);
            return leftEnter != rightEnter ? leftEnter < rightEnter : _clips[left].order > _clips[right].order;
        });
        _backOrderBuilt = true;
    }

    void Timeline::VisitClips(float time, Walk& walk) {
        walk.visits += _clips.size() + 1;
        if (_isUnsorted) {
            SortClips();
        }
        const bool backward = IsBackward();
        if (backward && !_backOrderBuilt) {
            BuildBackwardOrder();
        }
        const auto clipAt = [this, backward](size_t position) -> Clip& { return _clips[backward ? _backOrder[position] : position]; };
        const uint32_t epoch = _epoch;

        // The clips are in order of entering: past the first clip that has not been entered, none has
        for (size_t position = _cursor; position < _clips.size() && EnterTime(clipAt(position), backward) <= time; ++position) {
            Clip& clip = clipAt(position);
            if (!clip.done) {
                VisitClip(clip, time, walk, backward);
                if (walk.IsStopped()) {
                    break;  // a clip cancelled the run: nothing after it is called
                }
                if (_epoch != epoch) {
                    return;  // a clip sought: the cursor and the flags are those of the seek now
                }
            }
        }
        while (_cursor < _clips.size() && clipAt(_cursor).done) {
            ++_cursor;
        }
    }

    void Timeline::VisitClip(Clip& clip, float time, Walk& walk, bool backward) {
        if (clip.isCallback) {
            clip.done = true;
            if (clip.callback && !_silent) {
                clip.callback();
            }
            return;
        }

        // The active part of the slot in this direction: the delay is before it forward and after it backward
        const float activeStart = clip.start + clip.delay;
        const float end = EndOf(clip);
        const float enter = backward ? _end - end : activeStart;
        const float leave = backward ? _end - activeStart : end;
        if (clip.sub) {
            // Past the end the sub-timeline gets exactly its duration, so rounding of the subtraction cannot leave it unfinished.
            // The sub-timeline plays reversed as a whole in a backward iteration
            clip.sub->EvaluateWith(time >= leave ? clip.length : time - enter, walk, backward, _silent);
            clip.done = clip.sub->IsFinished();
            return;
        }

        if (time < enter) {
            return;
        }
        // A clip with no length, or one the time has passed, gets its final value exactly once
        clip.done = clip.length <= 0.0f || time >= leave;
        const float progress = clip.done ? 1.0f : (time - enter) / clip.length;
        clip.entered = clip.entered || (progress > 0.0f && progress < 1.0f);
        const bool jumped = clip.done && !clip.entered && !_silent;
        const uint32_t epoch = _epoch;
        if (clip.apply) {
            // Backward the same curve is walked back, so the final call is `Ease(type, 0)`: exactly `from`
            clip.apply(Ease(clip.ease, backward ? 1.0f - progress : progress));
        }
        if (jumped && clip.callback && _epoch == epoch && !walk.IsStopped()) {
            clip.callback();
        }
    }

    void Timeline::RestartClips() {
        _cursor = 0;
        for (Clip& clip : _clips) {
            clip.done = false;
            clip.entered = false;
            if (clip.sub) {
                clip.sub->Reset();
            }
        }
    }

}  // namespace BECore
