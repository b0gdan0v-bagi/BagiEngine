#pragma once

#include <BECore/Audio/AudioSettings.h>
#include <BECore/Audio/AudioTypes.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/Types/Types.h>

namespace BECore {

    class AudioManager;

    /// The level of the master as the control API, scripts and bindings name it; a bus is named by AudioBusKey()
    inline constexpr StringView kMasterLevelName = "master";

    /// One level of the mixer: a bus, or the master
    struct AudioLevelId {
        Optional<AudioBus> bus;  ///< empty: the master
    };

    /// The name of a bus: lower case, as the keys of `levels` of `audio_state`
    [[nodiscard]] PoolString AudioBusKey(AudioBus bus);

    /// The level of kMasterLevelName or of a bus's name; nothing for any other text. Interns nothing
    [[nodiscard]] Optional<AudioLevelId> FindAudioLevel(StringView name);

    [[nodiscard]] const AudioLevel& GetAudioLevel(const AudioManager& manager, AudioLevelId id);

    /// @p volume is a slider position (0 to 1), not a gain; it is clamped as by the setters of AudioManager
    void SetAudioLevelVolume(AudioManager& manager, AudioLevelId id, float volume);
    void SetAudioLevelMuted(AudioManager& manager, AudioLevelId id, bool muted);

}  // namespace BECore
