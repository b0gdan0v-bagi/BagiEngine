#include "TelemetryFrameTimes.h"

namespace BECore {

    void TelemetryFrameTimes::Add(const FrameStats& stats, double seconds) {
        if (stats.paused) {
            return;
        }
        const size_t bucket = std::min(static_cast<size_t>(std::max(stats.cpuMs, 0.0) / kBucketMs), kBucketCount - 1);
        ++_buckets[bucket];
        ++_count;

        const float cpuMs = static_cast<float>(stats.cpuMs);
        size_t position = _worstCount;
        while (position > 0 && _worst[position - 1].cpuMs < cpuMs) {
            --position;
        }
        if (position == kWorstFrames) {
            return;
        }
        _worstCount = std::min(_worstCount + 1, kWorstFrames);
        for (size_t i = _worstCount - 1; i > position; --i) {
            _worst[i] = _worst[i - 1];
        }
        const auto stageMs = [&stats](FrameStage stage) { return static_cast<float>(stats.GetStageMs(stage)); };
        _worst[position] = TelemetryWorstFrame{.t = seconds,
                                               .cpuMs = cpuMs,
                                               .updateMs = stageMs(FrameStage::Update),
                                               .sceneUpdateMs = stageMs(FrameStage::SceneUpdate),
                                               .renderMs = stageMs(FrameStage::Render),
                                               .sceneDrawMs = stageMs(FrameStage::SceneDraw),
                                               .presentMs = stageMs(FrameStage::Present),
                                               .waitMs = stageMs(FrameStage::Wait),
                                               .submitMs = stageMs(FrameStage::Submit)};
    }

    float TelemetryFrameTimes::GetPercentileMs(uint32_t percent) const {
        if (_count == 0) {
            return 0.0f;
        }
        const uint64_t rank = std::max<uint64_t>((_count * percent + 99) / 100, 1);  // of the frames in the order of their times, from 1
        uint64_t seen = 0;
        for (size_t bucket = 0; bucket + 1 < kBucketCount; ++bucket) {
            seen += _buckets[bucket];
            if (seen >= rank) {
                return std::min(static_cast<float>((bucket + 1) * kBucketMs), _worst[0].cpuMs);
            }
        }
        return _worst[0].cpuMs;
    }

}  // namespace BECore
