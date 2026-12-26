#pragma once

#include <BECore/Profiler/FrameStats/FrameStatsCollector.h>
#include <BECore/Types/Types.h>
#include <cstdint>
#include <expected>

namespace BECore {

    class CommandLine;

    /**
     * One machine-readable line of what the frames of a run cost: the nearest-rank p50 and p95 over the frames that follow a warm-up. A page
     * prints it when its address asks (`?frame-report=N`, tools/web/web_frames.py), any other program when `--frame-report=N` does. It reads
     * FrameStats and draws nothing, so the numbers carry no cost of a view. Main thread only.
     */
    class FrameReport {
    public:
        /// The frames left out at the start: content is still loading and shaders are compiled at their first draw
        static constexpr uint32_t kWarmUpFrames = 120;
        /// Bounds the memory the samples take
        static constexpr uint32_t kMaxFrames = 100'000;
        /// What the line starts with, for whoever searches a log for it; a JSON object follows
        static constexpr StringView kLinePrefix = "FrameReport: ";

        /// The frames the `frame-report` parameter of @p query asks for, nothing without the parameter; an error for a value that is no
        /// count from 1 to kMaxFrames
        [[nodiscard]] static std::expected<Optional<uint32_t>, String> FramesOfQuery(StringView query);

        /// The same for the `--frame-report` argument of @p commandLine
        [[nodiscard]] static std::expected<Optional<uint32_t>, String> FramesOfCommandLine(const CommandLine& commandLine);

        /// Reports over @p frames frames; takes the memory for them at once, so the measured frames allocate nothing for it
        explicit FrameReport(uint32_t frames);

        /// Takes a finished frame; the line, once, with the frame that completes the report. A held frame of a paused app is no frame of it.
        /// A GPU time of 0 is no value and is left out; `gpuMs` is null when no frame had one
        [[nodiscard]] Optional<String> Add(const FrameStats& stats);

    private:
        [[nodiscard]] String MakeLine();

        uint32_t _frames = 0;
        uint32_t _warmUpLeft = kWarmUpFrames;
        bool _done = false;
        Vector<double> _cpuMs;
        Vector<double> _gpuMs;
        Vector<double> _frameMs;
        Vector<double> _drawCalls;
        Vector<double> _triangles;
    };

}  // namespace BECore
