#include "AudioControl.h"

#include <BECore/Audio/AudioControlAnswers.h>
#include <BECore/Audio/AudioLevels.h>
#include <BECore/Audio/AudioManager.h>
#include <BECore/Control/ControlCall.h>
#include <BECore/Control/ControlParams.h>
#include <BECore/Control/ControlService.h>
#include <BECore/Reflection/ClassMeta.h>

namespace BECore {

    namespace {

        /// The list of valid `bus` values comes from `AudioBus`, so a new bus shows in the text without an edit here
        String BusErrorText() {
            String text;
            AppendFormat(text, "'bus' has to be \"{}\"", kMasterLevelName);
            const auto& buses = EnumUtils<AudioBus>::Values();
            for (size_t i = 0; i < buses.size(); ++i) {
                if (i + 1 == buses.size()) {
                    AppendFormat(text, " or \"{}\"", AudioBusKey(buses[i]).ToStringView());
                } else {
                    AppendFormat(text, ", \"{}\"", AudioBusKey(buses[i]).ToStringView());
                }
            }
            return text;
        }

        AudioLevelAnswer LevelAnswer(const AudioLevel& level) {
            AudioLevelAnswer answer;
            answer.muted = level._muted;
            answer.volume = static_cast<double>(level._volume);
            return answer;
        }

        AudioLevelsAnswer LevelsAnswer(const AudioSettings& settings) {
            AudioLevelsAnswer answer;
            answer.master = LevelAnswer(settings._master);
            answer.music = LevelAnswer(settings.LevelOf(AudioBus::Music));
            answer.sfx = LevelAnswer(settings.LevelOf(AudioBus::Sfx));
            answer.ui = LevelAnswer(settings.LevelOf(AudioBus::Ui));
            return answer;
        }

        void HandleState(ControlCall& call, const AudioManager& manager) {
            AudioStateAnswer answer;
            if (const auto& backend = manager.GetBackend()) {
                answer.backend = PoolString::Intern(backend->GetTypeMeta().typeName);
                answer.voices = manager.GetEffectVoiceCount();
            }
            answer.playing = manager.GetPlayingCount();
            answer.started = manager.GetStartedCount();
            answer.requested = manager.GetRequestCount();
            answer.levels = LevelsAnswer(manager.GetSettings());

            const AudioMusicState music = manager.GetMusicState();
            if (!music.clip.Empty()) {
                answer.music.clip = music.clip;
            }
            answer.music.playing = music.playing;
            answer.music.loop = music.loop;
            answer.music.volume = static_cast<double>(music.volume);
            answer.music.fading = music.fading;

            Vector<AudioPlayRecord> records;
            manager.GetRecentPlays(records);
            answer.recent.reserve(records.size());
            for (const AudioPlayRecord& record : records) {
                AudioRecentPlay item;
                item.bus = AudioBusKey(record.bus);
                item.clip = record.clip;
                item.index = record.index;
                item.played = record.played;
                item.volume = static_cast<double>(record.volume);
                answer.recent.push_back(item);
            }
            call.ReplyObject(answer);
        }

        void HandleSet(ControlCall& call, AudioManager& manager) {
            const JsonView params = call.Params();
            const auto busName = GetParamString(params, "bus");
            const Optional<AudioLevelId> level = busName ? FindAudioLevel(StringView(*busName)) : std::nullopt;
            if (!level) {
                call.Fail(ControlErrors::kInvalidParams, BusErrorText());
                return;
            }
            const bool hasVolume = FindGivenParam(params, "volume").has_value();
            const bool hasMuted = FindGivenParam(params, "muted").has_value();
            const auto volume = GetParamNumber(params, "volume");
            const auto muted = GetParamBool(params, "muted");
            if ((hasVolume && !volume) || (hasMuted && !muted)) {
                call.Fail(ControlErrors::kInvalidParams, "'volume' has to be a number and 'muted' a boolean");
                return;
            }
            if (!volume && !muted) {
                call.Fail(ControlErrors::kInvalidParams, "give 'volume', 'muted' or both");
                return;
            }
            // Written so that NaN is refused too
            if (volume && !(*volume >= 0.0 && *volume <= 1.0)) {
                call.Fail(ControlErrors::kInvalidParams, "'volume' has to be a number from 0 to 1");
                return;
            }
            if (volume) {
                SetAudioLevelVolume(manager, *level, static_cast<float>(*volume));
            }
            if (muted) {
                SetAudioLevelMuted(manager, *level, *muted);
            }
            call.ReplyObject(LevelsAnswer(manager.GetSettings()));
        }

    }  // namespace

    void RegisterAudioControl(ControlService& service, AudioManager& manager) {
        service.RegisterHandler("audio_state", [&manager](ControlCall& call) { HandleState(call, manager); });
        service.RegisterHandler("audio_set", [&manager](ControlCall& call) { HandleSet(call, manager); });

        service.DescribeMethod("audio_state", {"The audio backend, the levels and the last sounds the app asked for", {}, /*quiet=*/true});
        service.DescribeMethod("audio_set", {"Sets the volume or the mute of the master or a bus",
                                             {{"bus", "string", true, "master, sfx, music or ui"},
                                              {"volume", "number", false, "slider position 0 to 1, anything else is refused (the gain is its cube)"},
                                              {"muted", "boolean", false, "true mutes, false unmutes"}}});
    }

}  // namespace BECore
