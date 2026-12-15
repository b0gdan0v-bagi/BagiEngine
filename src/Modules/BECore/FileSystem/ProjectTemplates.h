#pragma once

#include <BECore/File/Path.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/Types/Types.h>
#include <expected>

namespace BECore {

    class FileSystem;

    /// Below a content root: the templates a program ships, a project folder each
    inline constexpr StringView kProjectTemplatesFolder = "templates";

    /// A project folder that new projects are copied from
    struct ProjectTemplate {
        PoolString id;  ///< the name of its folder
        String name;
        String description;
        Path folder;
    };

    /// The template folders of the content roots, lowest priority first; the open project's own is content of the user, not of the program
    Vector<Path> ProjectTemplateFolders(const FileSystem& fileSystem);

    /// The templates right below @p folder, by id. One whose manifest does not read is left out with a warning; a missing @p folder holds none
    Vector<ProjectTemplate> ListProjectTemplates(const Path& folder);

    /**
     * @brief Makes a project named @p name in @p target, which has to be new or empty: a copy of @p templateFolder with a manifest of its own
     *
     * Entries whose name starts with a dot are not copied. The files that connect a terminal agent to the editor's MCP server follow
     * (ProjectAgentConfig.h), each unless the template has a file of that name. The manifest holds @p name, the template's start scene and the running versions,
     * and is written last, so a folder that a crash left half made is no project. A failure leaves nothing of the copy behind.
     *
     * @return the line to show the person
     */
    std::expected<void, String> CreateProjectFromTemplate(const Path& templateFolder, const Path& target, StringView name);

}  // namespace BECore
