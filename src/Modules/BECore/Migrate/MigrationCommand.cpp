#include "MigrationCommand.h"

#include <BECore/File/File.h>
#include <BECore/Migrate/MigrationRegistry.h>

namespace BECore::Migrate {

    namespace {

        constexpr StringView kUsage = "usage: BagiMigrate [FOLDER | --root DIR] [--check] [--out DIR] [--backup DIR] [--content-version N] [--print-content-version]";

        constexpr StringView kRootFlag = "--root";
        constexpr StringView kCheckFlag = "--check";
        constexpr StringView kOutFlag = "--out";
        constexpr StringView kBackupFlag = "--backup";
        constexpr StringView kContentVersionFlag = "--content-version";
        constexpr StringView kPrintContentVersionFlag = "--print-content-version";

        std::unexpected<String> Refuse(StringView reason) {
            return std::unexpected(Format("migrate: {}\n{}", reason, kUsage));
        }

        bool IsSameFolder(StringView first, StringView second) {
            const auto one = WeaklyCanonicalPath(first);
            const auto other = WeaklyCanonicalPath(second);
            return one && other ? Path(*one) == Path(*other) : first == second;
        }

        /// The flag @p name takes @p value
        std::expected<void, String> TakeValue(MigrationRequest& request, StringView name, StringView value) {
            if (name == kOutFlag) {
                request.options.out = Path(value);
            } else if (name == kBackupFlag) {
                request.options.backup = Path(value);
            } else {
                request.contentVersion = StringUtils::ParseNumber<uint32_t>(value);
                if (!request.contentVersion) {
                    return Refuse(Format("{} needs a whole number, not '{}'", name, value));
                }
            }
            return {};
        }

    }  // namespace

    std::expected<MigrationRequest, String> ParseMigrationArguments(Span<const String> arguments) {
        MigrationRequest request;
        Optional<StringView> folder;
        Optional<StringView> rootFlag;
        for (size_t i = 0; i < arguments.size(); ++i) {
            const StringView argument = arguments[i];
            if (!argument.starts_with("-")) {
                if (folder) {
                    return Refuse(Format("two folders: '{}' and '{}'", *folder, argument));
                }
                folder = argument;
                continue;
            }
            if (argument == kCheckFlag) {
                request.options.check = true;
                continue;
            }
            if (argument == kPrintContentVersionFlag) {
                request.printContentVersion = true;
                continue;
            }
            const size_t equals = argument.find('=');
            const StringView name = argument.substr(0, equals);
            if (name != kRootFlag && name != kOutFlag && name != kBackupFlag && name != kContentVersionFlag) {
                return Refuse(Format("unknown argument '{}'", argument));
            }
            StringView value;
            if (equals != StringView::npos) {
                value = argument.substr(equals + 1);
            } else if (i + 1 < arguments.size() && !StringView(arguments[i + 1]).starts_with("-")) {
                value = arguments[++i];
            }
            if (value.empty()) {
                return Refuse(Format("{} needs a value", name));
            }
            if (name == kRootFlag) {
                rootFlag = value;
            } else if (auto taken = TakeValue(request, name, value); !taken) {
                return std::unexpected(std::move(taken.error()));
            }
        }
        if (folder && rootFlag && !IsSameFolder(*folder, *rootFlag)) {
            return Refuse("the folder and --root differ");
        }
        if (rootFlag || folder) {
            request.root = Path(rootFlag ? *rootFlag : *folder);
        }
        return request;
    }

    MigrationRunReport RunMigrationCommand(const MigrationRequest& request, const MigrationRegistry& registry) {
        const uint32_t latest = registry.EngineTrack().Latest();
        if (request.printContentVersion) {
            return {.output = Format("{}\n", latest)};
        }
        if (request.contentVersion && *request.contentVersion != latest) {
            return {.errors = Format("migrate: this tool migrates to content version {}, not {}: the engine's checkout and the program differ\n", latest, *request.contentVersion),
                    .exitCode = kMigrationExitError};
        }
        return RunMigration(request.root, registry, request.options);
    }

}  // namespace BECore::Migrate
