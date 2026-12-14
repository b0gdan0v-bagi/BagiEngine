#include "MigrationRegistry.h"

#include <BECore/Config/ContentVersion.h>
#include <BECore/Format/Format.h>
#include <BECore/Utils/AsciiText.h>

namespace BECore::Migrate {

    namespace {

        bool IsNameCharacter(char letter) {
            return AsciiText::IsAlpha(letter) || AsciiText::IsDigit(letter) || letter == '_' || letter == '-';
        }

        /// Letters, digits, `_` and `-`, the first a letter or a digit
        bool IsName(StringView text) {
            if (text.empty() || text.front() == '_' || text.front() == '-') {
                return false;
            }
            for (const char letter : text) {
                if (!IsNameCharacter(letter)) {
                    return false;
                }
            }
            return true;
        }

        /// A name that starts with a letter: it ends an attribute name
        bool IsTrackName(StringView text) {
            return IsName(text) && AsciiText::IsAlpha(text.front());
        }

        StringView FileNameOf(StringView path) {
            const size_t slash = path.find_last_of("/\\");
            return slash == StringView::npos ? path : path.substr(slash + 1);
        }

        std::expected<void, String> CheckStep(const MigrationStep& step, bool ofGame) {
            const StringView where = FileNameOf(step.origin);
            if (step.fromVersion < kUnversionedContentVersion) {
                return std::unexpected(Format("{}: the step '{}' has from_version {}: a number from {} up is expected", where, step.name, step.fromVersion, kUnversionedContentVersion));
            }
            if (!IsName(step.name)) {
                return std::unexpected(Format("{}: the step name '{}' is not a name", where, step.name));
            }
            if (!IsTrackName(step.track)) {
                return std::unexpected(Format("{}: the step '{}' has the track '{}': letters, digits, _ and - only", where, step.name, step.track));
            }
            if (ofGame && step.track == kEngineTrack) {
                return std::unexpected(Format("{}: the track '{}' is the engine's; a game's steps declare a track of their own", where, kEngineTrack));
            }
            if (step.run == nullptr) {
                return std::unexpected(Format("{}: the step '{}' has no function", where, step.name));
            }
            return {};
        }

        /// Of steps in version order: the versions run 1, 2, ... and no name is taken twice
        std::expected<void, String> CheckOrder(const MigrationTrack& track) {
            for (size_t i = 0; i < track.steps.size(); ++i) {
                const MigrationStep& step = track.steps[i];
                const uint32_t expected = kUnversionedContentVersion + static_cast<uint32_t>(i);
                if (i > 0 && step.fromVersion == track.steps[i - 1].fromVersion) {
                    const MigrationStep& other = track.steps[i - 1];
                    return std::unexpected(
                        Format("track {}: two steps from version {}: {} ({}) and {} ({})", track.name, step.fromVersion, other.name, FileNameOf(other.origin), step.name, FileNameOf(step.origin)));
                }
                if (step.fromVersion != expected) {
                    return std::unexpected(Format("track {}: step {} ({}) starts at version {}, {} expected (a gap)", track.name, step.name, FileNameOf(step.origin), step.fromVersion, expected));
                }
                for (size_t earlier = 0; earlier < i; ++earlier) {
                    const MigrationStep& other = track.steps[earlier];
                    if (other.name == step.name) {
                        return std::unexpected(Format("track {}: the step name {} is used twice ({} and {})", track.name, step.name, FileNameOf(other.origin), FileNameOf(step.origin)));
                    }
                }
            }
            return {};
        }

    }  // namespace

    uint32_t MigrationTrack::Latest() const {
        return steps.empty() ? kUnversionedContentVersion : steps.back().fromVersion + 1;
    }

    Span<const MigrationStep> MigrationTrack::StepsFrom(uint32_t version) const {
        return Span<const MigrationStep>(steps).subspan(version - kUnversionedContentVersion);
    }

    String MigrationTrack::VersionAttribute() const {
        return name == kEngineTrack ? String(kContentVersionAttribute) : Format("{}.{}", kContentVersionAttribute, name);
    }

    std::expected<MigrationRegistry, String> MigrationRegistry::Create(Span<const MigrationStep> engineSteps, Span<const MigrationStep> gameSteps) {
        MigrationRegistry registry;
        registry._tracks.push_back(MigrationTrack{kEngineTrack, {}});
        for (const MigrationStep& step : engineSteps) {
            if (auto checked = CheckStep(step, false); !checked) {
                return std::unexpected(std::move(checked.error()));
            }
            registry.Add(step);
        }
        for (const MigrationStep& step : gameSteps) {
            if (auto checked = CheckStep(step, true); !checked) {
                return std::unexpected(std::move(checked.error()));
            }
            registry.Add(step);
        }
        for (const MigrationTrack& track : registry._tracks) {
            if (auto checked = CheckOrder(track); !checked) {
                return std::unexpected(std::move(checked.error()));
            }
        }
        return registry;
    }

    void MigrationRegistry::Add(const MigrationStep& step) {
        // The engine's track keeps the front, the others are sorted by name behind it
        size_t track = 0;
        if (step.track != kEngineTrack) {
            track = 1;
            while (track < _tracks.size() && _tracks[track].name < step.track) {
                ++track;
            }
            if (track == _tracks.size() || _tracks[track].name != step.track) {
                _tracks.insert(_tracks.begin() + track, MigrationTrack{step.track, {}});
            }
        }
        Vector<MigrationStep>& steps = _tracks[track].steps;
        auto position = steps.end();
        while (position != steps.begin() && (position - 1)->fromVersion > step.fromVersion) {
            --position;
        }
        steps.insert(position, step);
    }

}  // namespace BECore::Migrate
