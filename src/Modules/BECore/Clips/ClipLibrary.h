#pragma once

#include <BECore/Clips/AnimationClip.h>
#include <BECore/Types/Types.h>
#include <expected>

namespace BECore {

    class ConfigManager;
    class IDeserializer;

    /**
     * @brief Reads a clip document and sanitizes it; a refusal carries one message per problem, each naming @p documentName
     *
     * The read is strict (a malformed number or boolean, an unknown enum name and an unknown key are errors) and any error refuses the
     * whole document. Beyond that a clip is refused for what `Sanitize()` would silently cut: more tracks, keys, path bytes, events or
     * sub-tracks than `ClipLimits`, a track with no key, an event or a sub-track with no name, and a sub-track whose speed is out of bounds. What the deserializer collected is left in it.
     */
    [[nodiscard]] std::expected<AnimationClip, Vector<String>> ReadClip(IDeserializer& deserializer, StringView documentName);

    /// `ReadClip` of a cooked document: its content stamp must name an `AnimationClip`, else it is refused
    [[nodiscard]] std::expected<AnimationClip, Vector<String>> ReadCookedClip(IDeserializer& deserializer, StringView documentName);

    /// `ReadClip` of the config @p configName of @p configs (`config/<name>.xml`, or a cooked `.bin`), nothing logged. A config that is not
    /// there is a refusal, and so is one that is no clip: an XML one whose document element is not `Clip`, a cooked one of another type
    [[nodiscard]] std::expected<AnimationClip, Vector<String>> ReadClipConfig(const ConfigManager& configs, StringView configName);

    /// `ReadClipConfig` of the config manager of the game, with every problem logged as one `LOG_ERROR`
    [[nodiscard]] std::expected<AnimationClip, Vector<String>> LoadClip(StringView configName);

    /// `ReadClipConfig` of @p configs, with every problem logged
    [[nodiscard]] std::expected<AnimationClip, Vector<String>> LoadClip(const ConfigManager& configs, StringView configName);

}  // namespace BECore
