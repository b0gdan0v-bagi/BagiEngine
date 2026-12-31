#pragma once

#include <BECore/File/Path.h>
#include <BECore/Types/Types.h>

namespace BECore {

    inline constexpr size_t kMaxMcpAppNameBytes = 48;
    inline constexpr size_t kMaxMcpAppDescriptionBytes = 200;

    /**
     * @brief What the program of an editor says of itself to an agent
     *
     * A project is somebody else's and a model reads these texts, so each is one bounded line, and a name, which is quoted in the
     * `instructions`, holds no `"` or `\` either.
     */
    struct McpAppIdentity {
        String name;         ///< empty when nothing names the program
        String version;      ///< `MAJOR.MINOR.PATCH`, empty for a program that keeps none
        String projectName;  ///< of the manifest, empty without one
        String projectDescription;
    };

    /**
     * @brief Puts the identity together
     *
     * The name is that of the manifest of @p contentRoots (FindManifestRoot), else @p windowTitle, else @p appName: the first that has
     * something left after cleaning. The version is read from @p programRoots only (FileSystem::GetProgramRoots), so a project cannot state one.
     */
    [[nodiscard]] McpAppIdentity ReadMcpAppIdentity(const Vector<Path>& contentRoots, const Vector<Path>& programRoots, StringView windowTitle, StringView appName);

}  // namespace BECore
