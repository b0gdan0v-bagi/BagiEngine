#include "ClipLibrary.h"

#include <BECore/Config/ConfigManager.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Reflection/IDeserializer.h>
#include <BECore/Reflection/SchemaHash.h>

namespace BECore {

    namespace {

        constexpr StringView kDocumentElement = "Clip";

        /// The refusal of @p problems, each one log line that quotes the file: a control character becomes '?' and a long message is cut
        std::unexpected<Vector<String>> Refusal(Vector<String> problems) {
            constexpr char kReplacement = '?';
            constexpr unsigned char kLastControl = 0x1F;
            constexpr unsigned char kDelete = 0x7F;
            constexpr unsigned char kContinuationMask = 0xC0;
            constexpr unsigned char kContinuationBits = 0x80;
            for (String& message : problems) {
                if (message.size() > ClipLimits::kMaxProblemBytes) {
                    size_t length = ClipLimits::kMaxProblemBytes;
                    // message[length] is the first byte left out: while it continues a character, the cut goes back
                    while (length > 0 && (static_cast<unsigned char>(message[length]) & kContinuationMask) == kContinuationBits) {
                        --length;
                    }
                    message.resize(length);
                }
                for (char& letter : message) {
                    const auto byte = static_cast<unsigned char>(letter);
                    if (byte <= kLastControl || byte == kDelete) {
                        letter = kReplacement;
                    }
                }
            }
            return std::unexpected(std::move(problems));
        }

        std::expected<AnimationClip, Vector<String>> Refuse(StringView documentName, StringView what) {
            return Refusal(Vector<String>{Format("Clip '{}': {}", documentName, what)});
        }

        /// What `Sanitize` would cut or drop without a word, said once per cause
        Vector<String> LimitProblems(const AnimationClip& clip, StringView documentName) {
            Vector<String> problems;
            if (clip.tracks.size() > ClipLimits::kMaxTracks) {
                problems.push_back(Format("Clip '{}': {} tracks, at most {}", documentName, clip.tracks.size(), ClipLimits::kMaxTracks));
            }
            for (size_t index = 0; index < clip.tracks.size(); ++index) {
                const ClipTrack& track = clip.tracks[index];
                if (track.keys.empty()) {
                    problems.push_back(Format("Clip '{}': track {} ('{}') has no key", documentName, index, track.path));
                } else if (track.keys.size() > ClipLimits::kMaxKeysPerTrack) {
                    problems.push_back(Format("Clip '{}': track {} has {} keys, at most {}", documentName, index, track.keys.size(), ClipLimits::kMaxKeysPerTrack));
                }
                if (track.path.size() > ClipLimits::kMaxPathBytes) {
                    problems.push_back(Format("Clip '{}': track {} has a path of {} bytes, at most {}", documentName, index, track.path.size(), ClipLimits::kMaxPathBytes));
                }
            }
            if (clip.events.size() > ClipLimits::kMaxEvents) {
                problems.push_back(Format("Clip '{}': {} events, at most {}", documentName, clip.events.size(), ClipLimits::kMaxEvents));
            }
            for (size_t index = 0; index < clip.events.size(); ++index) {
                const ClipEventKey& event = clip.events[index];
                if (event.name.empty()) {
                    problems.push_back(Format("Clip '{}': event {} has no name", documentName, index));
                } else if (event.name.size() > ClipLimits::kMaxEventNameBytes) {
                    problems.push_back(Format("Clip '{}': event {} has a name of {} bytes, at most {}", documentName, index, event.name.size(), ClipLimits::kMaxEventNameBytes));
                }
            }
            if (clip.subTracks.size() > ClipLimits::kMaxSubTracks) {
                problems.push_back(Format("Clip '{}': {} sub-tracks, at most {}", documentName, clip.subTracks.size(), ClipLimits::kMaxSubTracks));
            }
            for (size_t index = 0; index < clip.subTracks.size(); ++index) {
                const ClipSubTrack& subTrack = clip.subTracks[index];
                if (subTrack.target.size() > ClipLimits::kMaxTargetBytes) {
                    problems.push_back(Format("Clip '{}': sub-track {} has a target of {} bytes, at most {}", documentName, index, subTrack.target.size(), ClipLimits::kMaxTargetBytes));
                }
                switch (subTrack.kind) {
                    case ClipSubTrackKind::Clip:
                        if (subTrack.clip.empty()) {
                            problems.push_back(Format("Clip '{}': sub-track {} has no clip name", documentName, index));
                        } else if (subTrack.clip.size() > ClipLimits::kMaxClipNameBytes) {
                            problems.push_back(Format("Clip '{}': sub-track {} has a clip name of {} bytes, at most {}", documentName, index, subTrack.clip.size(), ClipLimits::kMaxClipNameBytes));
                        }
                        if (!ClipLimits::IsValidSubTrackSpeed(subTrack.speed)) {
                            problems.push_back(
                                Format("Clip '{}': sub-track {} has a speed of {}, from {} to {}", documentName, index, subTrack.speed, ClipLimits::kMinSubTrackSpeed, ClipLimits::kMaxSubTrackSpeed));
                        }
                        break;
                    case ClipSubTrackKind::Particle:
                        if (!(subTrack.length > 0.0f)) {
                            problems.push_back(Format("Clip '{}': sub-track {} is a particle effect with a length of {}, it must be above 0", documentName, index, subTrack.length));
                        }
                        break;
                    case ClipSubTrackKind::Sound:
                        if (subTrack.target.empty()) {
                            problems.push_back(Format("Clip '{}': sub-track {} is a sound with no target", documentName, index));
                        }
                        break;
                }
            }
            return problems;
        }

    }  // namespace

    std::expected<AnimationClip, Vector<String>> ReadClip(IDeserializer& deserializer, StringView documentName) {
        AnimationClip clip;
        // A boolean that is not one would read as false in silence, and a misspelt key would leave what it was meant to write at its default
        deserializer.SetStrictValues(true);
        deserializer.SetDiagnostics(DiagnosticsMode::Error);
        clip.Deserialize(deserializer);
        deserializer.FinishLoad();
        if (deserializer.HasErrors()) {
            Vector<String> problems;
            for (const DeserializeError& error : deserializer.GetErrors()) {
                problems.push_back(Format("Clip '{}': {}{}{}", documentName, error.path, error.path.empty() ? "" : ": ", error.errorMessage));
            }
            return Refusal(std::move(problems));
        }
        if (Vector<String> problems = LimitProblems(clip, documentName); !problems.empty()) {
            return Refusal(std::move(problems));
        }
        clip.Sanitize();
        return clip;
    }

    std::expected<AnimationClip, Vector<String>> ReadCookedClip(IDeserializer& deserializer, StringView documentName) {
        // A cooked document has no element name: its content stamp says what it was cooked as, and read by name another type would pass for an empty clip
        const auto stamp = ReadContentStamp(deserializer);
        if (!stamp.has_value()) {
            return Refuse(documentName, stamp.error());
        }
        if (const StringView expected = AnimationClip::GetStaticTypeName(); StringView(stamp->rootType) != expected) {
            return Refuse(documentName, Format("the cooked config holds a '{}', not a '{}'", stamp->rootType, expected));
        }
        return ReadClip(deserializer, documentName);
    }

    std::expected<AnimationClip, Vector<String>> ReadClipConfig(const ConfigManager& configs, StringView configName) {
        const UniquePtr<IDeserializer> deserializer = configs.CreateDeserializer(configName);
        if (!deserializer) {
            return Refuse(configName, "there is no such config");
        }
        if (configs.IsBinaryConfig(configName)) {
            return ReadCookedClip(*deserializer, configName);
        }
        if (const StringView element = configs.GetConfig(configName).Name(); element != kDocumentElement) {
            return Refuse(configName, Format("the document element is '{}', not '{}'", element, kDocumentElement));
        }
        return ReadClip(*deserializer, configName);
    }

    std::expected<AnimationClip, Vector<String>> LoadClip(StringView configName) {
        return LoadClip(CoreManager::GetConfigManager(), configName);
    }

    std::expected<AnimationClip, Vector<String>> LoadClip(const ConfigManager& configs, StringView configName) {
        auto loaded = ReadClipConfig(configs, configName);
        if (!loaded.has_value()) {
            for (const String& problem : loaded.error()) {
                LOG_ERROR("{}", problem);
            }
        }
        return loaded;
    }

}  // namespace BECore
