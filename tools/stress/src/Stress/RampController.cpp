#include "RampController.h"

#include <EASTL/sort.h>

namespace BECore::Stress {

    namespace {

        /// Room for the ramp line with large numbers in every key, so that writing it does not grow the string
        constexpr size_t kLineReserve = 1024;

        /// The count after @p count on the way up: x kRampGrowth, at least +1, never above kMaxCount
        uint32_t Grown(uint32_t count) {
            const auto scaled = static_cast<uint64_t>(static_cast<double>(count) * kRampGrowth);
            const uint64_t next = std::max<uint64_t>(scaled, uint64_t{count} + 1);
            return static_cast<uint32_t>(std::min<uint64_t>(next, kMaxCount));
        }

        double MeasuredMs(const StressSample& sample, StressMeasure measure) {
            switch (measure) {
                case StressMeasure::Work:
                    return sample.workMs;
                case StressMeasure::Cpu:
                    return sample.cpuMs;
                case StressMeasure::Frame:
                    return sample.frameMs;
            }
            return sample.workMs;
        }

        /// The widest bracket the bisection leaves: kRampPrecision of @p lo, at least 1
        uint32_t Resolution(uint32_t lo) {
            return std::max<uint32_t>(1, static_cast<uint32_t>(static_cast<double>(lo) * kRampPrecision));
        }

    }  // namespace

    RampController::RampController(StressMeasure measure, double budgetMs, uint32_t maxFrames) : _measure(measure), _budgetMs(budgetMs), _maxFrames(maxFrames) {}

    RampNext RampController::OnFrame(const StressSample& sample) {
        if (_phase == RampPhase::Done) {
            return {_count, true};
        }
        ++_result.frames;
        if (_result.frames > _maxFrames) {
            _result.aborted = true;
            Finish(_lo, false, _loMeans);
            return {_count, true};
        }
        if (_settleLeft > 0) {
            --_settleLeft;
            return {_count, false};
        }

        _stepSum.Add(sample);
        _window[_measured++] = MeasuredMs(sample, _measure);
        if (_measured < kMeasureFrames) {
            return {_count, false};
        }

        // The step is over: its verdict is the percentile of the measured frames, on a sorted copy (no allocation)
        ++_result.steps;
        Array<double, kMeasureFrames> sorted = _window;
        eastl::sort(sorted.begin(), sorted.end());
        _stepMeans = _stepSum.Mean();
        OnStepEnd(NearestRank(sorted, kRampPercentile) <= _budgetMs);
        return {_count, _phase == RampPhase::Done};
    }

    void RampController::OnStepEnd(bool passed) {
        switch (_phase) {
            case RampPhase::Growing:
                if (passed) {
                    RaiseLo();
                    if (_count == kMaxCount) {
                        _result.capped = true;
                        Finish(_count, true, _stepMeans);
                    } else {
                        Show(Grown(_count));
                    }
                } else if (_lo == 0) {
                    Finish(0, true, _stepMeans);  // even the start does not fit
                } else {
                    _hi = _count;
                    _phase = RampPhase::Bisecting;
                    Narrow();
                }
                break;
            case RampPhase::Bisecting:
                if (passed) {
                    RaiseLo();
                } else {
                    _hi = _count;
                }
                Narrow();
                break;
            case RampPhase::Verifying:
                if (passed) {
                    Finish(_count, true, _stepMeans);
                } else if (_stepDowns >= kMaxStepDowns) {
                    Finish(_count, false, _stepMeans);
                } else if (_count <= _stepDown) {
                    Finish(0, false, _stepMeans);  // stepped down to nothing: no count was verified
                } else {
                    ++_stepDowns;
                    Show(_count - _stepDown);
                }
                break;
            case RampPhase::Done:
                break;
        }
    }

    void RampController::RaiseLo() {
        _lo = _count;
        _loMeans = _stepMeans;
    }

    void RampController::Narrow() {
        if (_hi - _lo <= Resolution(_lo)) {
            _phase = RampPhase::Verifying;
            _stepDown = Resolution(_lo);
            Show(_lo);
        } else {
            Show(_lo + (_hi - _lo) / 2);
        }
    }

    void RampController::Show(uint32_t count) {
        _count = count;
        _settleLeft = kSettleFrames;
        _measured = 0;
        _stepSum = {};
    }

    void RampController::Finish(uint32_t count, bool verified, const SampleMeans& means) {
        _phase = RampPhase::Done;
        _result.objectsAt60fps = count;
        _result.verified = verified;
        if (count != 0) {
            static_cast<SampleMeans&>(_result) = means;
        }
    }

    String FormatRampLine(const RampResult& result, StressMeasure measure, const RampRunContext& context) {
        JsonLineWriter line(kLineReserve);
        // Sorted by key, byte order, as the fixed run's line is
        line.AddBool("aborted", result.aborted);
        line.AddBool("allocTracking", context.allocTracking);
        line.AddInteger("atlases", context.atlases);
        line.AddNumber("awakeBodies", result.physics.awakeBodies);
        line.AddText("backend", context.target.backend);
        line.AddNumber("budgetMs", context.budgetMs);
        line.AddBool("capped", result.capped);
        line.AddInteger("churn", context.load.churn);
        line.AddNumber("contacts", result.physics.contacts);
        line.AddBool("culling", context.target.culling);
        line.AddInteger("decals", context.load.decals);
        line.AddNumber("drawMs", result.stages.drawMs);
        line.AddInteger("frames", result.frames);
        line.AddNumber("gpuMs", result.stages.gpuMs);
        line.AddBool("interleave", context.interleave);
        line.AddBool("lod", context.target.lod);
        line.AddBool("manualClock", context.manualClock);
        line.AddText("measure", ToFlagValue(measure));
        line.AddInteger("measureFrames", kMeasureFrames);
        line.AddBool("mix", context.load.mix);
        line.AddText("mode", "ramp");
        line.AddInteger("objectsAt60fps", result.objectsAt60fps);
        line.AddText("physicsFloor", ToFlagValue(context.load.physicsFloor));
        line.AddText("physicsMode", ToFlagValue(context.load.physicsMode));
        line.AddText("physicsShape", ToFlagValue(context.load.physicsShape));
        line.AddInteger("physicsThreads", context.physicsThreads);
        line.AddText("platform", context.target.platform);
        line.AddNumber("presentMs", result.stages.presentMs);
        line.AddText("scene", ToFlagValue(context.scene));
        line.AddInteger("settleFrames", kSettleFrames);
        line.AddBool("shadow", context.target.shadow);
        line.AddInteger("spriteSize", context.load.spriteSize);
        line.AddNumber("stepMs", result.physics.stepMs);
        line.AddInteger("steps", result.steps);
        line.AddNumber("submitMs", result.stages.submitMs);
        line.AddText("terrainLayers", ToFlagValue(context.load.terrainLayers));
        line.AddNumber("updateMs", result.stages.updateMs);
        line.AddBool("verified", result.verified);
        line.AddNumber("waitMs", result.stages.waitMs);
        line.AddInteger("world", context.load.world);
        return line.Finish();
    }

}  // namespace BECore::Stress
