#pragma once

#include <BECore/File/Path.h>
#include <BECore/Types/Types.h>
#include <Widgets/Projects/Builds/BagiCi.h>
#include <Widgets/Projects/Builds/BagiCiRunner.h>
#include <Widgets/Projects/ProjectLibrary.h>
#include <expected>

namespace BECore {

    /// The first build of each project of @p builds, which has the one sent last first
    [[nodiscard]] Vector<BagiCiBuild> LatestBuilds(const Vector<BagiCiBuild>& builds);

    /**
     * @brief Brings one sent build to this computer: a folder that has it already, else a `get` into a new folder of the projects folder
     *
     * It never writes over a folder, and records the origin only of what the program says it put there.
     */
    class ProjectFetch {
    public:
        ProjectFetch(UniquePtr<IBagiCiRunner> runner, ProjectLibrary library) : _runner(std::move(runner)), _library(std::move(library)) {}

        /**
         * @brief Takes @p build: the folder that holds it already (nothing runs), or nothing when a download started
         *
         * The error says why it does neither: newer content, no @p program, a folder that cannot be made, a download that still runs.
         */
        [[nodiscard]] std::expected<Optional<Path>, String> Start(const Optional<String>& program, const BagiCiBuild& build);

        /// The end of the download, answered once: the folder, or why there is none
        [[nodiscard]] Optional<std::expected<Path, String>> Poll();

        [[nodiscard]] float GetProgress() const {
            return _runner->GetProgress();
        }

        void Cancel();

        [[nodiscard]] bool IsRunning() const {
            return _runner->IsRunning();
        }

    private:
        /// A folder of the projects folder for @p project that nothing has taken
        [[nodiscard]] std::expected<Path, String> NewFolder(StringView project) const;

        UniquePtr<IBagiCiRunner> _runner;
        ProjectLibrary _library;
        BagiCiBuild _build;
        Path _folder;
        bool _cancelled = false;
    };

}  // namespace BECore
