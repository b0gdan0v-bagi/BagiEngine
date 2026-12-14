#pragma once

#include <BECore/Migrate/MigrationStep.h>
#include <BECore/Types/Types.h>
#include <cstdint>
#include <expected>

namespace BECore::Migrate {

    /// The steps of one track in version order: the first takes a file of version 1
    struct MigrationTrack {
        StringView name;
        Vector<MigrationStep> steps;

        /// The version a file has after every step
        [[nodiscard]] uint32_t Latest() const;
        /// The steps a file at @p version still needs; @p version is from 1 to Latest()
        [[nodiscard]] Span<const MigrationStep> StepsFrom(uint32_t version) const;
        /// The root attribute that records the version of a file for this track
        [[nodiscard]] String VersionAttribute() const;
    };

    class MigrationRegistry {
    public:
        /**
         * @brief The tracks of @p engineSteps and @p gameSteps, or the reason they are refused
         *
         * The steps may come in any order. A track starts at version 1 and has no gap, no second step from one version and no
         * name twice. A step of @p gameSteps may not take the engine's track.
         */
        [[nodiscard]] static std::expected<MigrationRegistry, String> Create(Span<const MigrationStep> engineSteps, Span<const MigrationStep> gameSteps = {});

        /// The engine's track first, also with no step, then the others by name: a game's steps see files at the engine's version
        [[nodiscard]] Span<const MigrationTrack> Tracks() const {
            return _tracks;
        }
        [[nodiscard]] const MigrationTrack& EngineTrack() const {
            return _tracks.front();
        }

    private:
        MigrationRegistry() = default;

        void Add(const MigrationStep& step);

        Vector<MigrationTrack> _tracks;
    };

}  // namespace BECore::Migrate
