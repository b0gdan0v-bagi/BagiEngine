// The content migration as a program of its own, for a checkout (tools/migrate/CLAUDE.md). An app's own steps are sources added to
// its target (BECore/Migrate/CLAUDE.md)

#include <BECore/Migrate/MigrationCommand.h>
#include <BECore/Migrate/MigrationRegistry.h>
#include <BECore/Migrate/Steps/EngineSteps.h>
#include <cstdio>

namespace {

    void Write(std::FILE* stream, BECore::StringView text) {
        std::fwrite(text.data(), 1, text.size(), stream);  //-NoStd: the report is the program's output, no logger runs
    }

}  // namespace

int main(int argc, char* argv[]) {
    using namespace BECore;
    using namespace BECore::Migrate;

    const Vector<String> arguments(argv + 1, argv + argc);
    const auto request = ParseMigrationArguments(arguments);
    if (!request) {
        Write(stderr, Format("{}\n", request.error()));
        return kMigrationExitError;
    }
    const auto registry = MigrationRegistry::Create(EngineMigrationSteps(), RegisteredMigrationSteps());
    if (!registry) {
        Write(stderr, Format("migrate: {}\n", registry.error()));
        return kMigrationExitError;
    }
    const MigrationRunReport report = RunMigrationCommand(*request, *registry);
    Write(stdout, report.output);
    Write(stderr, report.errors);
    return report.exitCode;
}
