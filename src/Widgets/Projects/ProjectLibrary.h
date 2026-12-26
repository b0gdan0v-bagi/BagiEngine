#pragma once

#include <BECore/File/Path.h>
#include <BECore/Types/Types.h>
#include <cstdint>
#include <expected>

namespace BECore {

    /// In the editor's user folder (`EditorUserDirectory`): the projects this editor knows
    inline constexpr StringView kProjectLibraryFile = "projects.json";

    /// The sent build a folder was fetched from
    struct ProjectOrigin {
        String project;
        int64_t build = 0;
        String sha256;
        String machine;
        String madeAt;
    };

    struct LibraryProject {
        /// Of the manifest, else of the folder
        String name;
        Path folder;
        Optional<ProjectOrigin> origin;
    };

    /**
     * @brief The projects of this computer: the folders directly below the projects folder and those this editor opened or fetched before
     *
     * Nothing is kept in memory: every call reads the file, since another editor may have written it, and only the two `Record` calls write it,
     * with the keys this build does not know. A file that cannot be read whole gives what of it can, and is moved to `<name>.bad` by the first
     * write. An empty user directory keeps nothing.
     */
    class ProjectLibrary {
    public:
        ProjectLibrary(Path userDirectory, Path projectsFolder) : _userDirectory(std::move(userDirectory)), _projectsFolder(std::move(projectsFolder)) {}

        [[nodiscard]] const Path& GetProjectsFolder() const {
            return _projectsFolder;
        }

        /// The projects that have a manifest, the one opened or fetched last first, then the others by name
        [[nodiscard]] Vector<LibraryProject> List() const;

        /// The folder recorded for build @p build that is still a project
        [[nodiscard]] Optional<Path> FindBuild(int64_t build) const;

        /// Puts @p folder first; its origin stays
        [[nodiscard]] std::expected<void, String> RecordOpened(const Path& folder);

        /// Puts @p folder first with the origin @p origin
        [[nodiscard]] std::expected<void, String> RecordFetched(const Path& folder, ProjectOrigin origin);

    private:
        [[nodiscard]] std::expected<void, String> Record(const Path& folder, Optional<ProjectOrigin> origin);

        Path _userDirectory;
        Path _projectsFolder;
    };

}  // namespace BECore
