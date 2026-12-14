#pragma once

#include <BECore/Migrate/MigrationRun.h>
#include <BECore/Types/Types.h>
#include <cstdint>
#include <expected>

namespace BECore::Migrate {

    /// What the arguments of `BagiMigrate` ask for
    struct MigrationRequest {
        Path root{"."};
        MigrationRunOptions options;
        /// Nothing is migrated unless the engine's steps end at this version, so that a newer checkout does not write past what a program reads
        Optional<uint32_t> contentVersion;
        /// Only the version the engine's steps end at is printed
        bool printContentVersion = false;
    };

    /**
     * @brief `[FOLDER | --root DIR] [--check] [--out DIR] [--backup DIR] [--content-version N] [--print-content-version]`
     *
     * A value follows its flag as the next argument or after `=`. The error is the message for the console, with the usage line.
     */
    [[nodiscard]] std::expected<MigrationRequest, String> ParseMigrationArguments(Span<const String> arguments);

    [[nodiscard]] MigrationRunReport RunMigrationCommand(const MigrationRequest& request, const MigrationRegistry& registry);

}  // namespace BECore::Migrate
