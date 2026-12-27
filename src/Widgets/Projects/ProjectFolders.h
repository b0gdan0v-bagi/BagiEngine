#pragma once

#include <BECore/File/Path.h>
#include <BECore/Types/Types.h>

/// Where the editor puts projects and how it names their folders
namespace BECore {

    /// @p text without the spaces at its ends
    [[nodiscard]] StringView TrimmedSpaces(StringView text);

    /// The name of an app as the name of a folder; empty when nothing of it can be one
    [[nodiscard]] String FolderNameOf(StringView name);

    /// @p folder as folders are kept and compared: lexically normal, with no separator at its end
    [[nodiscard]] Path ComparableFolder(const Path& folder);

    /// Where new projects go: a folder of the engine's own below the person's documents. It may not exist; empty when SDL knows no folder
    [[nodiscard]] Path DocumentsProjectsFolder();

}  // namespace BECore
