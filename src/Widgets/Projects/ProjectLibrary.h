#pragma once

#include <BECore/File/Path.h>
#include <BECore/FileSystem/SentProject.h>
#include <BECore/Types/Types.h>
#include <cstdint>
#include <expected>

namespace BECore {

    /// In the editor's user folder (`EditorUserDirectory`): the projects this editor knows
    inline constexpr StringView kProjectLibraryFile = "projects.json";

    struct LibraryProject {
        /// Of the manifest, else of the folder
        String name;
        Path folder;
        /// The sent build the folder came from or was sent as, as the folder records it
        Optional<ProjectBuildRecord> record;
    };

    class ProjectLibrary;

    /// The library of this editor: its list in the editor's user folder, its projects folder the one in the person's documents
    [[nodiscard]] ProjectLibrary MakeEditorProjectLibrary();

    /// The first folder of @p projects that records build @p build
    [[nodiscard]] Optional<Path> FindBuildFolder(const Vector<LibraryProject>& projects, int64_t build);

    /**
     * @brief The projects of this computer: the folders directly below the projects folder and those this editor opened, fetched or sent before
     *
     * Nothing is kept in memory: every call reads the files, since another editor may have written them. The list of folders is written by the
     * two `Record` calls only, with the keys this build does not know. A list that cannot be read whole gives what of it can, and is moved aside by
     * the first write; one that cannot be read now gives no row and takes no write (`UserFileState`). An empty user directory keeps no list.
     */
    class ProjectLibrary {
    public:
        ProjectLibrary(Path userDirectory, Path projectsFolder) : _userDirectory(std::move(userDirectory)), _projectsFolder(std::move(projectsFolder)) {}

        [[nodiscard]] const Path& GetProjectsFolder() const {
            return _projectsFolder;
        }

        /// Whether a list of folders is kept: without one `RecordOpened` is always refused
        [[nodiscard]] bool KeepsList() const {
            return !_userDirectory.Empty();
        }

        /// The projects that have a manifest, the one opened, fetched or sent last first, then the others by name. When the list of folders cannot be
        /// read now, @p error gets the sentence and only the folders of the projects folder are listed
        [[nodiscard]] Vector<LibraryProject> List(String* error = nullptr) const;

        /// The folder of List() that records build @p build
        [[nodiscard]] Optional<Path> FindBuild(int64_t build) const {
            return FindBuildFolder(List(), build);
        }

        /// Puts @p folder first
        [[nodiscard]] std::expected<void, String> RecordOpened(const Path& folder);

        /// Writes @p record into the folder @p folder and puts it first. The error is that of the folder's record alone: a list that cannot be written
        /// is only logged
        [[nodiscard]] std::expected<void, String> RecordBuild(const Path& folder, const ProjectBuildRecord& record);

    private:
        Path _userDirectory;
        Path _projectsFolder;
    };

}  // namespace BECore
