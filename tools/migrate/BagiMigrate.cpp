// The content migration as a program of its own, for a checkout (tools/migrate/CLAUDE.md). An app's own steps are sources added to
// its target (BECore/Migrate/CLAUDE.md)

#include <BECore/Migrate/MigrationCommand.h>
#include <BECore/Migrate/MigrationRegistry.h>
#include <BECore/Migrate/Steps/EngineSteps.h>
#include <cstdio>

#if defined(_WIN32)
#include <BECore/File/File.h>
#include <cwchar>
#endif

namespace {

    void Write(std::FILE* stream, BECore::StringView text) {
        std::fwrite(text.data(), 1, text.size(), stream);  //-NoStd: the report is the program's output, no logger runs
    }

    int Migrate(const BECore::Vector<BECore::String>& arguments) {
        using namespace BECore;
        using namespace BECore::Migrate;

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

}  // namespace

#if defined(_WIN32)
// The wide one: the narrow main is handed the arguments in the ANSI code page, which cannot name every folder
int wmain(int argc, wchar_t* argv[]) {
    BECore::Vector<BECore::String> arguments;
    for (int i = 1; i < argc; ++i) {
        arguments.push_back(BECore::WideToUtf8(argv[i], std::wcslen(argv[i])));
    }
    return Migrate(arguments);
}
#else
int main(int argc, char* argv[]) {
    return Migrate(BECore::Vector<BECore::String>(argv + 1, argv + argc));
}
#endif
