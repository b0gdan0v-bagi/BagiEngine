#pragma once

#include <BECore/Reflection/IDeserializer.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Time/FrameDemand.h>
#include <BECore/Types/Types.h>
#include <expected>

namespace BECore {

    /// `--frames=always|on-demand`: the pacing mode of one run, over the one of the config
    namespace FramePacingArguments {
        inline constexpr StringView kFrames = "--frames";
        inline constexpr StringView kAlways = "always";
        inline constexpr StringView kOnDemand = "on-demand";
    }  // namespace FramePacingArguments

    /**
     * @brief The child element `framePacing` of config/ApplicationConfig.xml: whether the main loop runs frames on demand, and how it treats
     * decorative loops then (`Time/CLAUDE.md`, "The loop"). Every field has the default of a missing attribute.
     */
    struct FramePacingSettings {
        BE_CLASS(FramePacingSettings)

        /// A slower rate is refused: the interval of one far below is no length of a wait any more
        static constexpr double kMinDecorativeFps = 1.0;

        BE_REFLECT_FIELD FramePacingMode _mode = FramePacingMode::Always;
        BE_REFLECT_FIELD double _decorativeFps = FramePacingParams::kDefaultDecorativeFps;
        BE_REFLECT_FIELD double _decorativeIdleSeconds = FramePacingParams::kDefaultIdleSeconds;  ///< without input; zero or less: never idle
        BE_REFLECT_FIELD bool _lowPower = false;
    };

    /// What the reflection cannot refuse: a `decorativeFps` below the limit or not finite is an error appended to @p errors, and the field gets its default
    void CheckFramePacingSettings(FramePacingSettings& settings, Vector<DeserializeError>& errors);

    /// The parameters of FrameDemand that checked @p settings ask for
    [[nodiscard]] FramePacingParams MakeFramePacingParams(const FramePacingSettings& settings);

    /// The mode asked for this run: `--frames=` of @p args, else @p fileMode. Another value, or the flag without one, is an error: the message for the log
    [[nodiscard]] std::expected<FramePacingMode, String> RequestedFramePacing(FramePacingMode fileMode, Span<const String> args);

}  // namespace BECore
