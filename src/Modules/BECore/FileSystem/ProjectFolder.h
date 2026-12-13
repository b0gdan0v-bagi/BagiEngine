#pragma once

#include <BECore/File/Path.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Types/Types.h>
#include <expected>

namespace BECore {

    class CommandLine;
    class FileSystem;

    /// At the root of a project folder: its presence marks the folder as a project, and it is read before any of the project's content is mounted
    inline constexpr StringView kProjectManifestFile = "project.xml";

    /// `--project=<dir>`
    inline constexpr StringView kProjectFlag = "--project";

    /// The exit code of a program that was asked for a project it cannot open
    inline constexpr int kProjectExitUsage = 2;

    /// The root element of the manifest, `<project name="..." startScene="..."/>`; both attributes are required and not empty
    struct ProjectManifest {
        BE_CLASS(ProjectManifest)

        BE_REFLECT_FIELD String _name;
        BE_REFLECT_FIELD PoolString _startScene;
    };

    /**
     * @brief Reads the manifest of the project in @p folder
     *
     * An unknown key is a logged warning, not an error, so a newer manifest still opens. The error is a message for the console that names the file.
     */
    std::expected<ProjectManifest, String> ReadProjectManifest(const Path& folder);

    /**
     * @brief Opens the project the program was asked for: FileSystem::SetProjectFolder() for the folder of `--project=<dir>`, else for
     * @p fallbackFolder when it has a manifest
     *
     * With neither, nothing happens. Call where FileSystem::SetProjectFolder() may be called.
     *
     * @return an error line for a flag without a value, a folder that does not exist or cannot be a project, or a manifest that does not read
     */
    std::expected<void, String> OpenProjectFromCommandLine(FileSystem& fileSystem, const CommandLine& commandLine, const Path& fallbackFolder = {});

}  // namespace BECore
