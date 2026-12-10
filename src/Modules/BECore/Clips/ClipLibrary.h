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
     * whole document. Beyond that a clip is refused for what `Sanitize()` would silently cut: more tracks, keys or path bytes than
     * `ClipLimits`, and a track with no key. What the deserializer collected is left in it.
     */
    [[nodiscard]] std::expected<AnimationClip, Vector<String>> ReadClip(IDeserializer& deserializer, StringView documentName);

    /// `ReadClip` of the config @p configName (`config/<name>.xml`, or a cooked `.bin`), with every problem logged. A config that is not
    /// there is a refusal, and so is one that is no clip: an XML one whose document element is not `Clip`, a cooked one of another type
    [[nodiscard]] std::expected<AnimationClip, Vector<String>> LoadClip(StringView configName);

    /// The same of a config of @p configs
    [[nodiscard]] std::expected<AnimationClip, Vector<String>> LoadClip(const ConfigManager& configs, StringView configName);

}  // namespace BECore
