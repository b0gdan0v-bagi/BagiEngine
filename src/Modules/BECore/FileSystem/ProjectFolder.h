#pragma once

#include <BECore/Config/ContentVersion.h>
#include <BECore/File/Path.h>
#include <BECore/FileSystem/ProjectMigration.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/FunctionRef.h>
#include <expected>

namespace BECore {

    class CommandLine;
    class FileSystem;

    /// At the root of a project folder: its presence marks the folder as a project, and it is read before any of the project's content is mounted
    inline constexpr StringView kProjectManifestFile = "project.xml";

    /// The root element of the manifest, and the attribute that tells it from another `<project>` document
    inline constexpr StringView kProjectManifestElement = "project";
    inline constexpr StringView kProjectStartSceneAttribute = "startScene";

    /// The other attributes of the manifest; `engineVersion` is written by a save of any file of the project (StampProjectManifest), like `contentVersion` (ContentVersion.h)
    inline constexpr StringView kProjectNameAttribute = "name";
    inline constexpr StringView kProjectDescriptionAttribute = "description";
    inline constexpr StringView kEngineVersionAttribute = "engineVersion";

    /// `--project=<dir>`
    inline constexpr StringView kProjectFlag = "--project";

    /// The exit code of a program that was asked for a project it cannot open
    inline constexpr int kProjectExitUsage = 2;

    /// Below a project folder: the originals of the files a migration rewrote, a folder per content version they were at
    inline constexpr StringView kProjectBackupFolder = ".bagi-backup";

    /// What brings an older project up to date on open, the originals into `backup`: MigrateProjectContent, or a test's stand-in
    using ProjectMigrator = FunctionRef<std::expected<void, String>(const Path& folder, const Path& backup)>;

    /// The root element of the manifest, `<project name="..." startScene="..."/>`; those two are required and not empty
    struct ProjectManifest {
        BE_CLASS(ProjectManifest)

        BE_REFLECT_FIELD String _name;
        BE_REFLECT_FIELD PoolString _startScene;
        /// kEngineVersion of the program that last wrote the project; empty when not recorded
        BE_REFLECT_FIELD String _engineVersion;
        /// kContentVersion of the program that last wrote the project
        BE_REFLECT_FIELD Optional<uint32_t> _contentVersion;
        BE_REFLECT_FIELD String _description;
    };

    /// The content versions a project holds; each is kContentVersion when nothing says otherwise
    struct ProjectContentVersions {
        /// Of the content files alone: an old record in the manifest over current files asks for no migration
        uint32_t oldest = kContentVersion;
        /// Of the content files and the manifest
        uint32_t newest = kContentVersion;
    };

    /**
     * @brief Reads the manifest of the project in @p folder
     *
     * An unknown key is a logged warning, not an error, so a newer manifest still opens. The error is a message for the console that names the file.
     */
    std::expected<ProjectManifest, String> ReadProjectManifest(const Path& folder);

    /**
     * @brief The highest of @p roots (lowest first, as FileSystem::GetContentRoots) that has a manifest file at its top, empty when none has
     *
     * For a package made from a project: its content root keeps the manifest and is not opened as a project folder. Only the given roots are
     * looked at, never the working directory.
     */
    Path FindManifestRoot(const Vector<Path>& roots);

    /**
     * @brief The versions of @p manifest and of every content file (IsContentRoot) under `<folder>/config`
     *
     * A file that does not parse, or whose version is no number, is left out: the loader reports it.
     */
    ProjectContentVersions ReadProjectContentVersions(const Path& folder, const ProjectManifest& manifest);

    /**
     * @brief Writes kEngineVersion and kContentVersion into the manifest of @p folder, keeping the rest of its text byte for byte
     *
     * Writes nothing when both are recorded already.
     */
    std::expected<void, String> StampProjectManifest(const Path& folder);

    /**
     * @brief What a writer of content calls after it wrote @p written: inside the open project, the write is counted
     * (FileSystem::GetProjectWriteCount()) and the manifest is stamped
     *
     * Without a project, and for a file outside its folder (a content overlay), nothing happens. A failed stamp is a logged warning: the
     * content is saved already.
     */
    void NoteProjectFileWritten(const FileSystem& fileSystem, const Path& written);

    /**
     * @brief Whether this program, started again on @p folder, would open it as a project; writes nothing
     *
     * For the roots of @p fileSystem: the manifest, FileSystem::CheckProjectFolder(), no newer content and, for older content, the dry pass of
     * the migration. The project that is open is refused as such.
     *
     * @return an error line that says why not
     */
    std::expected<void, String> CheckProjectOpens(const FileSystem& fileSystem, const Path& folder);

    /**
     * @brief Opens the project the program was asked for: FileSystem::SetProjectFolder() for the folder of `--project=<dir>`, else for
     * @p fallbackFolder when it has a manifest
     *
     * With neither, nothing happens. Call where FileSystem::SetProjectFolder() may be called.
     *
     * A project with content newer than kContentVersion is refused. One with an older content file is handed to @p migrate first, which
     * rewrites its files, unless the command line has a content overlay; it is refused when a file is still older afterwards. A newer
     * engine version in the manifest is only a warning: the content version alone says whether the files can be read.
     *
     * @return an error line for a flag without a value, a folder that does not exist or cannot be a project, a manifest that does not read,
     * or content of another version
     */
    std::expected<void, String> OpenProjectFromCommandLine(FileSystem& fileSystem, const CommandLine& commandLine, const Path& fallbackFolder = {}, ProjectMigrator migrate = &MigrateProjectContent);

}  // namespace BECore
