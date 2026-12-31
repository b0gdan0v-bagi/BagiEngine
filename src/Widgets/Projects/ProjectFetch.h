#pragma once

#include <BECore/File/Path.h>
#include <BECore/Types/Types.h>
#include <Widgets/Artifacts/ArtifactGet.h>
#include <Widgets/Artifacts/BagiCi.h>
#include <Widgets/Artifacts/BagiCiRunner.h>
#include <Widgets/Projects/ProjectFingerprintJob.h>
#include <Widgets/Projects/ProjectLibrary.h>
#include <expected>

namespace BECore {

    /// The first build of each project of @p builds, which has the one sent last first
    [[nodiscard]] Vector<BagiCiBuild> LatestBuilds(const Vector<BagiCiBuild>& builds);

    /**
     * @brief Brings one sent build to this computer: a folder that has it already, else a `get` into a new folder of the projects folder
     *
     * It never writes over a folder, and records the build only in a folder the program says it put it in. The answer of a download comes
     * after its files were read for that record.
     */
    class ProjectFetch {
    public:
        ProjectFetch(UniquePtr<IBagiCiRunner> runner, ProjectLibrary library, FingerprintThread thread = FingerprintThread::Background)
            : _get(std::move(runner)), _library(std::move(library)), _reading(thread) {}

        /**
         * @brief Takes @p build: the folder that holds it already (nothing runs), or nothing when a download started
         *
         * The error says why it does neither: newer content, no @p program, a folder that cannot be made, a download that still runs.
         */
        [[nodiscard]] std::expected<Optional<Path>, String> Start(const Optional<String>& program, const BagiCiBuild& build);

        /// The end of the download, answered once: the folder, or why there is none
        [[nodiscard]] Optional<std::expected<Path, String>> Poll();

        [[nodiscard]] float GetProgress() const {
            return _reading.IsRunning() ? 1.0f : _get.GetProgress().fraction;
        }

        /// The answer is then that the download was cancelled. A project that was downloaded all the same stays, with its record
        void Cancel();

        /// Downloading, or reading what was downloaded
        [[nodiscard]] bool IsRunning() const {
            return _get.IsRunning() || _reading.IsRunning();
        }

    private:
        /// The end of the reading of the downloaded files: records them and answers the download
        [[nodiscard]] Optional<std::expected<Path, String>> PollReading();
        /// @p result, unless the download was cancelled
        [[nodiscard]] std::expected<Path, String> Answered(std::expected<Path, String> result) const;
        /// A folder of the projects folder for @p project that nothing has taken
        [[nodiscard]] std::expected<Path, String> NewFolder(StringView project) const;

        ArtifactGet _get;
        ProjectLibrary _library;
        ProjectFingerprintJob _reading;
        BagiCiBuild _build;
        Path _folder;
        bool _cancelled = false;
    };

}  // namespace BECore
