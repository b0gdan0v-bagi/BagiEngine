#pragma once

#include <BECore/File/Path.h>
#include <BECore/Types/Types.h>
#include <expected>

namespace BECore {

    class FileSystem;

    /**
     * @brief Rewrites the content of the project in @p folder to kContentVersion with `tools/migrate/migrate.py` of the content roots, the
     * original of every rewritten file copied below @p backup first
     *
     * A dry pass comes first: a file the tool cannot migrate means nothing is written. Blocks until Python ends.
     *
     * @return for a failure, the reason: without the script or Python one line with what to run by hand, else the lines of the tool
     */
    [[nodiscard]] std::expected<void, String> MigrateProjectContent(const FileSystem& fileSystem, const Path& folder, const Path& backup);

}  // namespace BECore
