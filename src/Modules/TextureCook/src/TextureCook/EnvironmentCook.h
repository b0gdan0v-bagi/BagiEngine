#pragma once

#include <BECore/File/Path.h>
#include <BECore/Types/Types.h>
#include <TextureCook/TextureFolderCook.h>

namespace BECore {

    /// Whether a file named @p name is a source of the environment cook: a Radiance `.hdr`, or a `.skybox.xml` that names six cube faces
    [[nodiscard]] bool IsEnvironmentSourceName(StringView name);

    /**
     * @brief Cooks the environments among @p names, the files below @p assets (relative to it, sorted), into `<source>.env` beside each
     *
     * The rules are those of the picture cook (src/Modules/TextureCook/CLAUDE.md, "The environment cook"): a source whose key is current is
     * `UpToDate`, a cooked file that is not the cook's own fails its source, an `.env` whose source is gone is `Removed`, and a source that
     * fails is a `Failed` line while the others go on. @p report gets a line per source, in the order of the names, then the removals.
     */
    void CookEnvironments(const Path& assets, const Vector<String>& names, bool force, FunctionRef<void(const TextureCookFile&)> report);

}  // namespace BECore
