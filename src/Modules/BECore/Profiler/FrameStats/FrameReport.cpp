#include "FrameReport.h"

#include <BECore/Application/CommandLine.h>
#include <EASTL/sort.h>

namespace BECore {

    namespace {

        constexpr StringView kFramesParameter = "frame-report";
        constexpr StringView kFramesArgument = "--frame-report";
        constexpr uint64_t kPercentDenominator = 100;
        constexpr uint64_t kMedianPercent = 50;
        constexpr uint64_t kTailPercent = 95;

        /// @p name is what the error calls the value by
        [[nodiscard]] std::expected<Optional<uint32_t>, String> ParseFrames(StringView name, StringView value) {
            const Optional<uint32_t> frames = StringUtils::ParseNumber<uint32_t>(value);
            if (!frames || *frames == 0 || *frames > FrameReport::kMaxFrames) {
                return std::unexpected(Format("{} takes a number of frames from 1 to {}, not '{}'", name, FrameReport::kMaxFrames, value));
            }
            return Optional<uint32_t>(*frames);
        }

        /// The nearest-rank percentile of values sorted ascending, in integers so that no rounding moves the rank
        [[nodiscard]] double Percentile(const Vector<double>& sorted, uint64_t percent) {
            const uint64_t rank = (percent * sorted.size() + kPercentDenominator - 1) / kPercentDenominator;
            return sorted[static_cast<size_t>(rank - 1)];
        }

        /// Appends `,"name":{"p50":..,"p95":..}`, or `,"name":null` without a value; sorts @p values
        void AppendPercentiles(String& line, StringView name, Vector<double>& values) {
            if (values.empty()) {
                AppendFormat(line, ",\"{}\":null", name);
                return;
            }
            eastl::sort(values.begin(), values.end());
            AppendFormat(line, ",\"{}\":{{\"p50\":{:.3f},\"p95\":{:.3f}}}", name, Percentile(values, kMedianPercent), Percentile(values, kTailPercent));
        }

    }  // namespace

    std::expected<Optional<uint32_t>, String> FrameReport::FramesOfQuery(StringView query) {
        if (query.starts_with("?")) {
            query.remove_prefix(1);
        }
        for (const StringView part : StringUtils::Split(query, '&')) {
            const size_t equals = part.find('=');
            if (part.substr(0, equals) != kFramesParameter) {
                continue;
            }
            const StringView value = equals == StringView::npos ? StringView() : part.substr(equals + 1);
            return ParseFrames(kFramesParameter, value);
        }
        return Optional<uint32_t>();
    }

    std::expected<Optional<uint32_t>, String> FrameReport::FramesOfCommandLine(const CommandLine& commandLine) {
        const Optional<CommandLineArgument> argument = commandLine.Find(kFramesArgument);
        if (!argument) {
            return Optional<uint32_t>();
        }
        return ParseFrames(kFramesArgument, argument->value);
    }

    FrameReport::FrameReport(uint32_t frames) : _frames(frames) {
        _cpuMs.reserve(frames);
        _gpuMs.reserve(frames);
        _frameMs.reserve(frames);
        _drawCalls.reserve(frames);
        _triangles.reserve(frames);
    }

    Optional<String> FrameReport::Add(const FrameStats& stats) {
        if (_done || stats.paused) {
            return std::nullopt;
        }
        if (_warmUpLeft > 0) {
            --_warmUpLeft;
            return std::nullopt;
        }
        _cpuMs.push_back(stats.cpuMs);
        if (stats.gpuMs > 0.0) {
            _gpuMs.push_back(stats.gpuMs);
        }
        _frameMs.push_back(stats.frameMs);
        _drawCalls.push_back(static_cast<double>(stats.draws.drawCalls));
        _triangles.push_back(static_cast<double>(stats.draws.triangles));
        if (_cpuMs.size() < _frames) {
            return std::nullopt;
        }
        _done = true;
        return MakeLine();
    }

    String FrameReport::MakeLine() {
        String line;
        AppendFormat(line, "{}{{\"frames\":{},\"gpuFrames\":{}", kLinePrefix, _frames, _gpuMs.size());
        AppendPercentiles(line, "cpuMs", _cpuMs);
        AppendPercentiles(line, "gpuMs", _gpuMs);
        AppendPercentiles(line, "frameMs", _frameMs);
        AppendPercentiles(line, "drawCalls", _drawCalls);
        AppendPercentiles(line, "triangles", _triangles);
        line += "}";
        return line;
    }

}  // namespace BECore
