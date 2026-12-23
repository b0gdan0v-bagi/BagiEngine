#include "AudioLevels.h"

#include <BECore/Audio/AudioManager.h>

namespace BECore {

    namespace {

        /// The wire names of the buses
        struct BusNames {
            static constexpr auto sfx = "sfx"_intern;
            static constexpr auto music = "music"_intern;
            static constexpr auto ui = "ui"_intern;
        };

    }  // namespace

    PoolString AudioBusKey(AudioBus bus) {
        // No default: a new bus is a -Wswitch warning here, not a bus that shows as "sfx"
        switch (bus) {
            case AudioBus::Sfx:
                return BusNames::sfx;
            case AudioBus::Music:
                return BusNames::music;
            case AudioBus::Ui:
                return BusNames::ui;
        }
        return BusNames::sfx;
    }

    Optional<AudioLevelId> FindAudioLevel(StringView name) {
        if (name == kMasterLevelName) {
            return AudioLevelId{};
        }
        for (const AudioBus bus : EnumUtils<AudioBus>::Values()) {
            if (name == AudioBusKey(bus).ToStringView()) {
                return AudioLevelId{bus};
            }
        }
        return std::nullopt;
    }

    const AudioLevel& GetAudioLevel(const AudioManager& manager, AudioLevelId id) {
        const AudioSettings& settings = manager.GetSettings();
        return id.bus ? settings.LevelOf(*id.bus) : settings._master;
    }

    void SetAudioLevelVolume(AudioManager& manager, AudioLevelId id, float volume) {
        if (id.bus) {
            manager.SetBusVolume(*id.bus, volume);
        } else {
            manager.SetMasterVolume(volume);
        }
    }

    void SetAudioLevelMuted(AudioManager& manager, AudioLevelId id, bool muted) {
        if (id.bus) {
            manager.SetBusMuted(*id.bus, muted);
        } else {
            manager.SetMasterMuted(muted);
        }
    }

}  // namespace BECore
