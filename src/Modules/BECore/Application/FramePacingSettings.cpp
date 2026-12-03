#include "FramePacingSettings.h"

#include <BECore/Application/CommandLine.h>
#include <Generated/FramePacingSettings.gen.hpp>
#include <cmath>

namespace BECore {

    void CheckFramePacingSettings(FramePacingSettings& settings, Vector<DeserializeError>& errors) {
        if (std::isfinite(settings._decorativeFps) && settings._decorativeFps >= FramePacingSettings::kMinDecorativeFps) {
            return;
        }
        errors.push_back({.path = "framePacing.decorativeFps", .errorMessage = Format("must be {} or more", FramePacingSettings::kMinDecorativeFps)});
        settings._decorativeFps = FramePacingParams::kDefaultDecorativeFps;
    }

    FramePacingParams MakeFramePacingParams(const FramePacingSettings& settings) {
        return {.mode = settings._mode, .decorativeInterval = 1.0 / settings._decorativeFps, .idleSeconds = settings._decorativeIdleSeconds, .lowPower = settings._lowPower};
    }

    std::expected<FramePacingMode, String> RequestedFramePacing(FramePacingMode fileMode, Span<const String> args) {
        using namespace FramePacingArguments;
        CommandLine commandLine;
        commandLine.Set(args);
        const Optional<CommandLineArgument> flag = commandLine.Find(kFrames);
        if (!flag) {
            return fileMode;
        }
        if (flag->value == kAlways) {
            return FramePacingMode::Always;
        }
        if (flag->value == kOnDemand) {
            return FramePacingMode::OnDemand;
        }
        return std::unexpected(Format("{}='{}' is no frame pacing: {}={} or {}={}", kFrames, flag->value, kFrames, kAlways, kFrames, kOnDemand));
    }

}  // namespace BECore
