#pragma once

#include <BECore/File/Path.h>
#include <BECore/Types/Types.h>
#include <expected>

namespace BECore {

    /**
     * @brief Rewrites the content of the project in @p folder to kContentVersion with the migration steps of this program
     * (`Migrate/CLAUDE.md`), the original of every rewritten file copied below @p backup first
     *
     * A dry pass comes first: a file that cannot be migrated means nothing is written. Needs no file system service, tool or
     * Python.
     *
     * @return for a failure, the reason with the lines of the migration
     */
    [[nodiscard]] std::expected<void, String> MigrateProjectContent(const Path& folder, const Path& backup);

    /**
     * @brief The dry pass of MigrateProjectContent alone: whether the content of @p folder can be brought up to date. Writes nothing
     *
     * @return for a refusal, the reason with the lines of the migration
     */
    [[nodiscard]] std::expected<void, String> CheckProjectMigrates(const Path& folder);

}  // namespace BECore
